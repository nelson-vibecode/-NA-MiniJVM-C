#include "Client.hpp"
#include "Buffer.hpp"
#include "Connection.hpp"

#include <chrono>
#include <set>

namespace mc {

namespace {

enum class State { Login, Config, Play };

// IDs de pacotes do protocolo 769 (1.21.4). Confira na wiki.vg / minecraft.wiki
// se o servidor reclamar de algum pacote.
namespace login_cb {   // servidor -> cliente
constexpr int Disconnect = 0x00, Encryption = 0x01, Success = 0x02,
              Compression = 0x03, PluginRequest = 0x04;
}
namespace login_sb {   // cliente -> servidor
constexpr int Start = 0x00, PluginResponse = 0x02, Acknowledged = 0x03;
}
namespace cfg_cb {
constexpr int Disconnect = 0x02, Finish = 0x03, KeepAlive = 0x04, Ping = 0x05,
              KnownPacks = 0x0E;
}
namespace cfg_sb {
constexpr int ClientInfo = 0x00, AckFinish = 0x03, KeepAlive = 0x04, Pong = 0x05,
              KnownPacks = 0x07;
}
namespace play_cb {
constexpr int Disconnect = 0x1D, KeepAlive = 0x27, Login = 0x2C;
}
namespace play_sb {
constexpr int KeepAlive = 0x1A;
}

} // namespace

bool Client::run(const std::string& host, uint16_t port, const std::string& name, int seconds) {
    stop_ = false;
    Connection conn;
    bool reachedPlay = false;

    try {
        log_("Conectando em " + host + ":" + std::to_string(port) + " ...");
        conn.connect(host, port);

        // 1) Handshake (próximo estado = 2: login)
        {
            ByteWriter w;
            w.varint(kProtocolVersion);
            w.string(host);
            w.u16(port);
            w.varint(2);
            conn.sendPacket(0x00, w.data);
        }
        // 2) Login Start: nome + UUID (zerado; servidor offline ignora)
        {
            ByteWriter w;
            w.string(name);
            for (int i = 0; i < 16; ++i) w.u8(0);
            conn.sendPacket(login_sb::Start, w.data);
        }
        log_("Handshake e Login Start enviados como '" + name + "'");

        State state = State::Login;
        std::set<int> seenPlayIds;
        auto start = std::chrono::steady_clock::now();

        while (!stop_) {
            if (seconds > 0 && reachedPlay &&
                std::chrono::steady_clock::now() - start > std::chrono::seconds(seconds)) {
                log_("Tempo de teste concluído, desconectando.");
                break;
            }

            int32_t id;
            std::vector<uint8_t> payload;
            conn.readPacket(id, payload);
            ByteReader r(payload);

            switch (state) {
            case State::Login:
                if (id == login_cb::Compression) {
                    int32_t th = r.varint();
                    conn.setCompression(th);
                    log_("Compressão ativada (limite " + std::to_string(th) + " bytes)");
                } else if (id == login_cb::Success) {
                    log_("Login aceito!");
                    conn.sendPacket(login_sb::Acknowledged);
                    state = State::Config;
                    // Informações do cliente (idioma, distância de visão...)
                    ByteWriter w;
                    w.string("pt_br");
                    w.u8(8);        // view distance
                    w.varint(0);    // chat: habilitado
                    w.boolean(true);
                    w.u8(0x7F);     // partes da skin
                    w.varint(1);    // mão principal: direita
                    w.boolean(false);
                    w.boolean(true);
                    w.varint(0);    // partículas: todas
                    conn.sendPacket(cfg_sb::ClientInfo, w.data);
                } else if (id == login_cb::Disconnect) {
                    throw std::runtime_error("Servidor recusou o login: " + r.string());
                } else if (id == login_cb::Encryption) {
                    throw std::runtime_error(
                        "Servidor está em modo online (exige login Microsoft). "
                        "Use online-mode=false para teste.");
                } else if (id == login_cb::PluginRequest) {
                    int32_t msgId = r.varint();
                    ByteWriter w;
                    w.varint(msgId);
                    w.boolean(false); // não entendemos o canal
                    conn.sendPacket(login_sb::PluginResponse, w.data);
                } else {
                    log_("Login: pacote inesperado 0x" + std::to_string(id));
                }
                break;

            case State::Config:
                if (id == cfg_cb::Finish) {
                    conn.sendPacket(cfg_sb::AckFinish);
                    state = State::Play;
                    reachedPlay = true;
                    start = std::chrono::steady_clock::now();
                    log_("Configuração concluída, entrando no mundo (PLAY).");
                } else if (id == cfg_cb::KnownPacks) {
                    ByteWriter w;
                    w.varint(0); // não conhecemos nenhum pacote de dados
                    conn.sendPacket(cfg_sb::KnownPacks, w.data);
                } else if (id == cfg_cb::KeepAlive) {
                    ByteWriter w;
                    w.i64(r.i64());
                    conn.sendPacket(cfg_sb::KeepAlive, w.data);
                } else if (id == cfg_cb::Ping) {
                    ByteWriter w;
                    w.bytes(payload.data(), payload.size()); // devolve o mesmo int
                    conn.sendPacket(cfg_sb::Pong, w.data);
                } else if (id == cfg_cb::Disconnect) {
                    throw std::runtime_error("Servidor desconectou durante a configuração");
                }
                // Registry Data, Tags, Feature Flags etc. serão lidos nas próximas fases.
                break;

            case State::Play:
                if (id == play_cb::KeepAlive) {
                    ByteWriter w;
                    w.i64(r.i64());
                    conn.sendPacket(play_sb::KeepAlive, w.data);
                } else if (id == play_cb::Disconnect) {
                    throw std::runtime_error("Servidor desconectou você");
                } else if (id == play_cb::Login) {
                    log_("Pacote Login (play) recebido: você está no mundo!");
                } else if (seenPlayIds.insert(id).second) {
                    char buf[32];
                    snprintf(buf, sizeof buf, "0x%02X", id);
                    log_(std::string("Play: primeiro pacote ") + buf +
                         " (" + std::to_string(payload.size()) + " bytes)");
                }
                break;
            }
        }
    } catch (const std::exception& e) {
        log_(std::string("Erro: ") + e.what());
        return reachedPlay;
    }
    return reachedPlay;
}

} // namespace mc
