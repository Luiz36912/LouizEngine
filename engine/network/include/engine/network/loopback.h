#pragma once
#include <engine/network/packet_io.h>

#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace eng::net {

// Par de pontas ligadas pela memória: singleplayer usa o mesmo caminho do online,
// sem abrir portas. As duas pontas devem ficar na mesma thread.
class LoopbackIo final : public PacketIo {
public:
    static constexpr Address kPeer{0, 1}; // endereço da outra ponta
    static std::pair<std::unique_ptr<LoopbackIo>, std::unique_ptr<LoopbackIo>> createPair();

    void send(const Address& to, std::span<const std::byte> packet) override;
    std::optional<size_t> receive(Address& from, std::span<std::byte> buffer) override;

private:
    using Queue = std::deque<std::vector<std::byte>>;
    std::shared_ptr<Queue> incoming_;
    std::shared_ptr<Queue> outgoing_;
};

} // namespace eng::net
