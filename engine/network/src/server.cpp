#include <engine/network/server.h>

#include "protocol.h"
#include "rate_limiter.h"

#include <engine/crypto/handshake.h>

#include <algorithm>
#include <array>
#include <compare>
#include <map>
#include <optional>
#include <span>
#include <utility>

namespace eng::net {
namespace {

constexpr size_t kMaxPending = 256;
constexpr Seconds kPendingLifetime = 5;
constexpr Seconds kProofPeriod = 4; // o comprovante do endereço vale de 4 a 8 segundos
constexpr int kMaxPacketsPerCall = 4096;
// Respostas a quem ainda não se conectou, por endereço.
constexpr double kAnswersPerSecond = 50, kAnswersBurst = 100;
// Apertos de mão, que custam alguns décimos de milissegundo cada: por endereço e no total.
constexpr double kHandshakesPerSecond = 2, kHandshakesBurst = 20;
constexpr double kAllHandshakesPerSecond = 200, kAllHandshakesBurst = 200;
constexpr double kWrongPasswordCost = 5;
// Pacotes de um cliente já conectado; um jogador normal manda uns 100 por segundo.
constexpr double kPacketsPerSecond = 1000, kPacketsBurst = 5000;

} // namespace

struct Server::Impl {
    struct Route {
        size_t io = 0;
        Address address;
        auto operator<=>(const Route&) const = default;
    };
    struct Pending {
        uint64_t id = 0;
        crypto::Handshake handshake;
        std::vector<std::byte> reply;
        Seconds expires = 0;
    };
    struct Peer {
        PeerId number = 0;
        uint64_t id = 0;
        crypto::Key identity;
        Connection connection;
        Allowance packets;
    };

    explicit Impl(const ServerConfig& source) : config(source) {}

    ServerConfig config;
    crypto::Key proofKey = crypto::randomKey();
    std::vector<PacketIo*> ios;
    std::map<Route, Pending> pending;
    std::map<Route, Peer> peers;
    PeerId nextPeer = 1;
    AddressAllowance answers{kAnswersPerSecond, kAnswersBurst, randomId()};
    AddressAllowance handshakes{kHandshakesPerSecond, kHandshakesBurst, randomId()};
    Allowance allHandshakes;
    std::vector<ServerEvent> events;

    void send(const Route& route, std::span<const std::byte> packet) { ios[route.io]->send(route.address, packet); }
    void refuse(const Route& route, uint64_t id, Refusal reason) { send(route, refusedPacket(id, reason).data()); }
    void sayGoodbye(const Route& route, Peer& peer) {
        for (int i = 0; i < kDisconnectRepeats; ++i) send(route, peer.connection.goodbye());
    }

    Proof proofFor(const Route& route, uint64_t id, uint32_t period) const {
        ByteWriter data;
        data.u64(route.io);
        data.u32(route.address.ip);
        data.u16(route.address.port);
        data.u64(id);
        data.u32(period);
        return {period, crypto::sign(proofKey, data.data())};
    }

    // Motivo para não aceitar mais ninguém deste endereço.
    std::optional<Refusal> refusal(const Route& route) const {
        if (peers.contains(route)) return std::nullopt; // tomará o próprio lugar
        if (peers.size() >= config.maxPeers) return Refusal::Full;
        const uint32_t ip = route.address.ip;
        const auto same = std::ranges::count_if(peers, [&](const auto& entry) { return entry.first.address.ip == ip; });
        if (ip >> 24 != 127 && static_cast<size_t>(same) >= config.maxPerAddress) return Refusal::Crowded;
        return std::nullopt;
    }

    void handle(const Route& route, std::span<const std::byte> packet, Seconds now) {
        ByteReader in(packet);
        const auto type = static_cast<PacketType>(in.u8());
        if (type == PacketType::Payload || type == PacketType::Disconnect) return handleData(route, packet, now);
        const uint64_t value = in.u64();
        if (in.failed() || !answers.take(route.address.ip, now)) return;
        const auto period = static_cast<uint32_t>(now / kProofPeriod);

        if (type == PacketType::Request) {
            const uint64_t id = in.u64();
            if (in.failed() || packet.size() < kRequestSize) return;
            if (value != config.protocol) return refuse(route, id, Refusal::Incompatible);
            if (const auto reason = refusal(route)) return refuse(route, id, *reason);
            send(route, challengePacket(id, proofFor(route, id, period)).data());
        } else if (type == PacketType::Hello) {
            const Proof proof = readProof(in);
            if (in.failed() || proof.period > period || period - proof.period > 1) return;
            if (!crypto::equal(proof.tag, proofFor(route, value, proof.period).tag)) return;
            handleHello(route, value, in.bytes(in.remaining()), now);
        } else if (type == PacketType::Finish) {
            handleFinish(route, value, in.bytes(in.remaining()), now);
        }
    }

    // O endereço já foi provado; daqui em diante há memória e contas envolvidas.
    void handleHello(const Route& route, uint64_t id, std::span<const std::byte> message, Seconds now) {
        if (const auto peer = peers.find(route); peer != peers.end() && peer->second.id == id) return; // atrasado
        if (const auto known = pending.find(route); known != pending.end() && known->second.id == id)
            return send(route, known->second.reply);
        if (pending.size() >= kMaxPending && !pending.contains(route)) return;
        if (!handshakes.take(route.address.ip, now)) return;
        if (!allHandshakes.take(now, kAllHandshakesPerSecond, kAllHandshakesBurst)) return;
        crypto::Handshake handshake(crypto::Handshake::Side::Server, config.identity, config.password,
                                    prologue(config.protocol, id));
        if (handshake.read(message) != crypto::Handshake::Result::Ok) return;
        const ByteWriter reply = handshakePacket(PacketType::Reply, id, handshake.write());
        send(route, reply.data());
        pending.insert_or_assign(route, Pending{id, handshake, {reply.data().begin(), reply.data().end()}, now + kPendingLifetime});
    }

    void handleFinish(const Route& route, uint64_t id, std::span<const std::byte> message, Seconds now) {
        const auto entry = pending.find(route);
        if (entry == pending.end() || entry->second.id != id) return;
        crypto::Handshake handshake = entry->second.handshake; // um pacote inventado não pode estragar o verdadeiro
        const auto result = handshake.read(message);
        if (result == crypto::Handshake::Result::Invalid) return;
        pending.erase(entry);
        if (result == crypto::Handshake::Result::WrongPassword) {
            handshakes.take(route.address.ip, now, kWrongPasswordCost);
            return refuse(route, id, Refusal::Password);
        }
        if (const auto old = peers.find(route); old != peers.end()) { // reabriu o jogo antes do tempo limite
            events.push_back({ServerEvent::Type::Disconnected, old->second.number, {}});
            peers.erase(old);
        }
        if (const auto reason = refusal(route)) return refuse(route, id, *reason);
        const auto [send, receive] = handshake.ciphers();
        const PeerId number = nextPeer++;
        peers.emplace(route, Peer{number, id, handshake.peer(), Connection(send, receive, now), {}});
        events.push_back({ServerEvent::Type::Connected, number, {}});
    }

    void handleData(const Route& route, std::span<const std::byte> packet, Seconds now) {
        const auto found = peers.find(route);
        if (found == peers.end()) return;
        Peer& peer = found->second;
        std::vector<Message> messages;
        const auto received = peer.connection.receive(packet, now, messages);
        if (received == Connection::Received::Nothing) return; // talvez nem seja dele
        // Só o próprio cliente chega aqui: a cifra provou.
        const bool flooding = !peer.packets.take(now, kPacketsPerSecond, kPacketsBurst);
        if (received == Connection::Received::Goodbye || flooding) {
            if (flooding) sayGoodbye(route, peer);
            events.push_back({ServerEvent::Type::Disconnected, peer.number, {}});
            peers.erase(found);
            return;
        }
        for (Message& message : messages) events.push_back({ServerEvent::Type::Message, peer.number, std::move(message)});
    }
};

Server::Server(const ServerConfig& config) : impl_(std::make_unique<Impl>(config)) {}
Server::~Server() = default;

void Server::listen(PacketIo& io) { impl_->ios.push_back(&io); }
size_t Server::peerCount() const { return impl_->peers.size(); }

std::vector<ServerEvent> Server::receive(Seconds now) {
    std::array<std::byte, kMaxPacketSize> buffer;
    for (size_t io = 0; io < impl_->ios.size(); ++io) {
        Impl::Route route{io, {}};
        for (int i = 0; i < kMaxPacketsPerCall; ++i) {
            const auto size = impl_->ios[io]->receive(route.address, buffer);
            if (!size) break;
            impl_->handle(route, std::span(buffer).first(*size), now);
        }
    }
    std::erase_if(impl_->pending, [&](const auto& entry) { return entry.second.expires < now; });
    std::erase_if(impl_->peers, [&](auto& entry) {
        Impl::Peer& peer = entry.second;
        if (!peer.connection.timedOut(now) && !peer.connection.overloaded()) return false;
        impl_->sayGoodbye(entry.first, peer);
        impl_->events.push_back({ServerEvent::Type::Disconnected, peer.number, {}});
        return true;
    });
    return std::exchange(impl_->events, {});
}

void Server::flush(Seconds now) {
    for (auto& [route, peer] : impl_->peers) peer.connection.flush(*impl_->ios[route.io], route.address, now);
}

Connection* Server::find(PeerId number) {
    const auto found = std::ranges::find_if(impl_->peers, [&](const auto& entry) { return entry.second.number == number; });
    return found == impl_->peers.end() ? nullptr : &found->second.connection;
}

std::optional<Server::Origin> Server::origin(PeerId number) const {
    for (const auto& [route, peer] : impl_->peers)
        if (peer.number == number) return Origin{route.address, peer.identity};
    return std::nullopt;
}

void Server::disconnect(PeerId number) {
    std::erase_if(impl_->peers, [&](auto& entry) {
        if (entry.second.number != number) return false;
        impl_->sayGoodbye(entry.first, entry.second);
        return true;
    });
}

void Server::close() {
    for (auto& [route, peer] : impl_->peers) impl_->sayGoodbye(route, peer);
    impl_->peers.clear();
}

} // namespace eng::net
