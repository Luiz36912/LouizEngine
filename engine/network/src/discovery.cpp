#include <engine/network/discovery.h>

#include <algorithm>
#include <array>
#include <utility>

namespace eng::net {
namespace {
constexpr uint8_t kQuery = 0xD1;
constexpr uint8_t kReply = 0xD2;
constexpr size_t kQuerySize = 96; // maior que a resposta, para não servir de amplificador
constexpr size_t kMaxName = 48;
constexpr Seconds kQueryInterval = 0.5;
constexpr Seconds kPatience = 4; // sem resposta por tanto tempo, a partida acabou
constexpr int kMaxPerCall = 32; // uma enxurrada de pacotes não prende o jogo
constexpr size_t kMaxServers = 64;
} // namespace

DiscoveryResponder::DiscoveryResponder(const Address& discovery, uint64_t protocol, std::string name,
                                       uint16_t gamePort)
    : socket_(discovery, SocketMode::Shared), protocol_(protocol), name_(name.substr(0, kMaxName)),
      gamePort_(gamePort) {}

void DiscoveryResponder::update(uint32_t players) {
    std::array<std::byte, kMaxPacketSize> buffer;
    Address from;
    for (int i = 0; i < kMaxPerCall; ++i) {
        const auto size = socket_.receive(from, buffer);
        if (!size) break;
        ByteReader in(std::span(buffer).first(*size));
        if (!isLocalNetwork(from.ip)) continue; // a busca é só para a rede local
        if (in.u8() != kQuery || in.u64() != protocol_ || in.failed() || *size < kQuerySize) continue;
        ByteWriter out;
        out.u8(kReply);
        out.u64(protocol_);
        out.u16(gamePort_);
        out.u32(players);
        out.text(name_);
        socket_.send(from, out.data());
    }
}

DiscoveryClient::DiscoveryClient(const Address& target, uint64_t protocol)
    : socket_({kAnyIp, 0}, SocketMode::Shared), target_(target), protocol_(protocol) {}

void DiscoveryClient::update(Seconds now) {
    if (now - lastQuery_ >= kQueryInterval) {
        lastQuery_ = now;
        ByteWriter out;
        out.u8(kQuery);
        out.u64(protocol_);
        while (out.size() < kQuerySize) out.u8(0);
        socket_.send(target_, out.data());
    }
    std::array<std::byte, kMaxPacketSize> buffer;
    Address from;
    for (int i = 0; i < kMaxPerCall; ++i) {
        const auto size = socket_.receive(from, buffer);
        if (!size) break;
        ByteReader in(std::span(buffer).first(*size));
        if (in.u8() != kReply || in.u64() != protocol_) continue;
        FoundServer server;
        server.address = {from.ip, in.u16()};
        server.players = in.u32();
        server.name = in.text();
        server.seen = now;
        if (in.failed()) continue;
        const auto known = std::ranges::find(servers_, server.address, &FoundServer::address);
        if (known == servers_.end() && servers_.size() < kMaxServers) servers_.push_back(std::move(server));
        else if (known != servers_.end()) *known = std::move(server);
    }
    std::erase_if(servers_, [&](const FoundServer& server) { return now - server.seen > kPatience; });
}

} // namespace eng::net
