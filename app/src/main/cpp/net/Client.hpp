#pragma once
// Cliente de rede do Minecraft Java 1.21.4 (protocolo 769).
// Fase 1: handshake -> login offline -> configuração -> play (keep-alive).
#include <atomic>
#include <functional>
#include <string>

namespace mc {

constexpr int kProtocolVersion = 769; // 1.21.4

class Client {
public:
    using Logger = std::function<void(const std::string&)>;

    explicit Client(Logger log) : log_(std::move(log)) {}

    // Conecta e mantém a sessão por até `seconds` segundos (0 = até parar).
    // Devolve true se chegou ao estado PLAY.
    bool run(const std::string& host, uint16_t port, const std::string& name, int seconds);
    void stop() { stop_ = true; }

private:
    Logger log_;
    std::atomic<bool> stop_{false};
};

} // namespace mc
