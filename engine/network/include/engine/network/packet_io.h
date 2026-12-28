#pragma once
#include <engine/network/address.h>

#include <cstddef>
#include <optional>
#include <span>

namespace eng::net {

// Maior pacote enviado: cabe sem fragmentação em praticamente qualquer rede.
inline constexpr size_t kMaxPacketSize = 1200;

// Entrega de pacotes sem garantia nenhuma: podem sumir, repetir ou trocar de ordem.
class PacketIo {
public:
    virtual ~PacketIo() = default;
    virtual void send(const Address& to, std::span<const std::byte> packet) = 0;
    // Não bloqueia. Devolve o tamanho recebido, ou vazio se não houver nada.
    virtual std::optional<size_t> receive(Address& from, std::span<std::byte> buffer) = 0;
};

} // namespace eng::net
