#pragma once
#include <engine/network/packet_io.h>

#include <cstdint>

namespace eng::net {

enum class SocketMode {
    Normal,
    Shared, // vários programas podem escutar a mesma porta (busca de partidas)
};

class UdpSocket final : public PacketIo {
public:
    // Porta 0 = o sistema escolhe. Lança std::runtime_error.
    explicit UdpSocket(const Address& bind, SocketMode mode = SocketMode::Normal);
    ~UdpSocket() override;
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    void send(const Address& to, std::span<const std::byte> packet) override;
    std::optional<size_t> receive(Address& from, std::span<std::byte> buffer) override;
    uint16_t port() const { return port_; }

private:
    intptr_t handle_; // SOCKET no Windows, int no Linux
    uint16_t port_ = 0;
};

} // namespace eng::net
