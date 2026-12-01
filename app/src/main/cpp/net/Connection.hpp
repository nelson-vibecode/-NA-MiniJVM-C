#pragma once
// Conexão TCP + enquadramento de pacotes (com compressão zlib opcional).
#include <cstdint>
#include <string>
#include <vector>

namespace mc {

class Connection {
public:
    Connection() = default;
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    // Lança std::runtime_error em caso de falha.
    void connect(const std::string& host, uint16_t port, int timeoutSec = 10);
    void close();
    bool isOpen() const { return fd_ >= 0; }

    // threshold < 0 desliga a compressão.
    void setCompression(int32_t threshold) { threshold_ = threshold; }

    void sendPacket(int32_t id, const std::vector<uint8_t>& payload = {});
    // Bloqueia até chegar um pacote. Devolve o id e o corpo (sem o id).
    void readPacket(int32_t& id, std::vector<uint8_t>& payload);

private:
    void sendAll(const uint8_t* p, size_t n);
    void recvAll(uint8_t* p, size_t n);
    int32_t readVarIntFromSocket();

    int fd_ = -1;
    int32_t threshold_ = -1;
};

} // namespace mc
