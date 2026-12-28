#include "protocol.h"

#include <algorithm>
#include <array>

namespace eng::net {
namespace {

ByteWriter start(PacketType type, uint64_t value) {
    ByteWriter out;
    out.u8(static_cast<uint8_t>(type));
    out.u64(value);
    return out;
}
void write(ByteWriter& out, const Proof& proof) {
    out.u32(proof.period);
    out.bytes(proof.tag);
}

} // namespace

uint64_t randomId() {
    std::array<std::byte, 8> data{};
    crypto::random(data);
    return ByteReader(data).u64();
}

std::vector<std::byte> prologue(uint64_t protocol, uint64_t id) {
    ByteWriter out;
    out.text("eng");
    out.u64(protocol);
    out.u64(id);
    return {out.data().begin(), out.data().end()};
}

ByteWriter requestPacket(uint64_t protocol, uint64_t id) {
    ByteWriter out = start(PacketType::Request, protocol);
    out.u64(id);
    while (out.size() < kRequestSize) out.u8(0);
    return out;
}
ByteWriter challengePacket(uint64_t id, const Proof& proof) {
    ByteWriter out = start(PacketType::Challenge, id);
    write(out, proof);
    return out;
}
ByteWriter helloPacket(uint64_t id, const Proof& proof, std::span<const std::byte> handshake) {
    ByteWriter out = start(PacketType::Hello, id);
    write(out, proof);
    out.bytes(handshake);
    return out;
}
ByteWriter handshakePacket(PacketType type, uint64_t id, std::span<const std::byte> handshake) {
    ByteWriter out = start(type, id);
    out.bytes(handshake);
    return out;
}
ByteWriter refusedPacket(uint64_t id, Refusal reason) {
    ByteWriter out = start(PacketType::Refused, id);
    out.u8(static_cast<uint8_t>(reason));
    return out;
}

Proof readProof(ByteReader& in) {
    Proof proof{in.u32(), {}};
    const auto tag = in.bytes(proof.tag.size());
    if (!in.failed()) std::ranges::copy(tag, proof.tag.begin());
    return proof;
}

} // namespace eng::net
