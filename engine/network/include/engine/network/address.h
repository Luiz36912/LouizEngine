#pragma once
#include <compare>
#include <cstdint>
#include <string>

namespace eng::net {

// Endereço IPv4 e porta.
struct Address {
    uint32_t ip = 0; // a.b.c.d = a << 24 | b << 16 | c << 8 | d
    uint16_t port = 0;

    std::string text() const;
    auto operator<=>(const Address&) const = default;
};

inline constexpr uint32_t kAnyIp = 0;                    // todas as placas de rede
inline constexpr uint32_t kLocalIp = 127u << 24 | 1;     // só este computador
inline constexpr uint32_t kBroadcastIp = 0xFFFFFFFF;     // todos na rede local

// Endereços de casa e deste computador, que não existem na internet.
bool isLocalNetwork(uint32_t ip);

uint32_t localIp(); // o deste computador na rede em que ele está, para dizer a quem vai entrar; 0 se não estiver em nenhuma

// Aceita "192.168.0.5", "192.168.0.5:7777" e nomes como "jogo.exemplo.com:7777".
// Consultar um nome pode bloquear por alguns segundos. Lança std::runtime_error.
Address resolve(const std::string& text, uint16_t defaultPort);

} // namespace eng::net
