#include <engine/network/loopback.h>

#include <algorithm>

namespace eng::net {
namespace {
constexpr size_t kMaxQueued = 4096; // a outra ponta pode ter parado de ler
}

std::pair<std::unique_ptr<LoopbackIo>, std::unique_ptr<LoopbackIo>> LoopbackIo::createPair() {
    auto a = std::make_unique<LoopbackIo>();
    auto b = std::make_unique<LoopbackIo>();
    a->incoming_ = b->outgoing_ = std::make_shared<Queue>();
    b->incoming_ = a->outgoing_ = std::make_shared<Queue>();
    return {std::move(a), std::move(b)};
}

void LoopbackIo::send(const Address&, std::span<const std::byte> packet) {
    if (outgoing_->size() < kMaxQueued) outgoing_->emplace_back(packet.begin(), packet.end());
}

std::optional<size_t> LoopbackIo::receive(Address& from, std::span<std::byte> buffer) {
    if (incoming_->empty()) return std::nullopt;
    const std::vector<std::byte> packet = std::move(incoming_->front());
    incoming_->pop_front();
    const size_t size = std::min(packet.size(), buffer.size());
    std::copy_n(packet.begin(), size, buffer.begin());
    from = kPeer;
    return size;
}

} // namespace eng::net
