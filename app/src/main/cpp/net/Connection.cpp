#include "Connection.hpp"
#include "Buffer.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <zlib.h>

#include <cerrno>
#include <stdexcept>

namespace mc {

Connection::~Connection() { close(); }

void Connection::close() {
    if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
}

void Connection::connect(const std::string& host, uint16_t port, int timeoutSec) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    int rc = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res);
    if (rc != 0) throw std::runtime_error(std::string("DNS falhou: ") + gai_strerror(rc));

    int fd = -1;
    for (addrinfo* a = res; a; a = a->ai_next) {
        fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        timeval tv{timeoutSec, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) throw std::runtime_error("Não foi possível conectar em " + host);
    fd_ = fd;
}

void Connection::sendAll(const uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t w = ::send(fd_, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            throw std::runtime_error("Erro ao enviar dados");
        }
        p += w;
        n -= size_t(w);
    }
}

void Connection::recvAll(uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t r = ::recv(fd_, p, n, 0);
        if (r == 0) throw std::runtime_error("Servidor fechou a conexão");
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                throw std::runtime_error("Tempo esgotado esperando o servidor");
            throw std::runtime_error("Erro ao receber dados");
        }
        p += r;
        n -= size_t(r);
    }
}

int32_t Connection::readVarIntFromSocket() {
    uint32_t result = 0;
    int shift = 0;
    while (true) {
        uint8_t b;
        recvAll(&b, 1);
        result |= uint32_t(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
        if (shift >= 35) throw std::runtime_error("VarInt grande demais");
    }
    return int32_t(result);
}

void Connection::sendPacket(int32_t id, const std::vector<uint8_t>& payload) {
    ByteWriter body;
    body.varint(id);
    body.bytes(payload.data(), payload.size());

    ByteWriter frame;
    if (threshold_ >= 0) {
        if (int32_t(body.data.size()) >= threshold_) {
            uLongf cap = compressBound(uLong(body.data.size()));
            std::vector<uint8_t> comp(cap);
            if (compress(comp.data(), &cap, body.data.data(), uLong(body.data.size())) != Z_OK)
                throw std::runtime_error("Falha ao comprimir pacote");
            ByteWriter inner;
            inner.varint(int32_t(body.data.size())); // tamanho descomprimido
            inner.bytes(comp.data(), cap);
            frame.varint(int32_t(inner.data.size()));
            frame.bytes(inner.data.data(), inner.data.size());
        } else {
            frame.varint(int32_t(body.data.size() + 1));
            frame.varint(0); // 0 = não comprimido
            frame.bytes(body.data.data(), body.data.size());
        }
    } else {
        frame.varint(int32_t(body.data.size()));
        frame.bytes(body.data.data(), body.data.size());
    }
    sendAll(frame.data.data(), frame.data.size());
}

void Connection::readPacket(int32_t& id, std::vector<uint8_t>& payload) {
    int32_t length = readVarIntFromSocket();
    if (length <= 0 || length > 8 * 1024 * 1024)
        throw std::runtime_error("Tamanho de pacote inválido");

    std::vector<uint8_t> raw(static_cast<size_t>(length), 0);
    recvAll(raw.data(), raw.size());

    std::vector<uint8_t> body;
    if (threshold_ >= 0) {
        ByteReader r(raw);
        int32_t dataLen = r.varint();
        size_t consumed = raw.size() - r.remaining();
        if (dataLen == 0) {
            body.assign(raw.begin() + consumed, raw.end());
        } else {
            if (dataLen < 0 || dataLen > 32 * 1024 * 1024)
                throw std::runtime_error("Tamanho descomprimido inválido");
            body.resize(size_t(dataLen));
            uLongf out = uLongf(dataLen);
            if (uncompress(body.data(), &out, raw.data() + consumed,
                           uLong(raw.size() - consumed)) != Z_OK || out != uLongf(dataLen))
                throw std::runtime_error("Falha ao descomprimir pacote");
        }
    } else {
        body = std::move(raw);
    }

    ByteReader r(body);
    id = r.varint();
    size_t off = body.size() - r.remaining();
    payload.assign(body.begin() + off, body.end());
}

} // namespace mc
