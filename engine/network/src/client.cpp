#include <engine/network/client.h>

#include "protocol.h"

#include <array>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng::net {
namespace {

constexpr Seconds kRestartAfter = 2; // o comprovante do endereço vale pouco: sem resposta, pede outro

const char* explain(uint8_t refusal) {
    switch (static_cast<Refusal>(refusal)) {
    case Refusal::Full: return "o servidor está cheio";
    case Refusal::Incompatible: return "a versão do jogo é diferente da do servidor";
    case Refusal::Password: return "a senha da partida está errada ou não foi informada";
    case Refusal::Crowded: return "já há jogadores demais neste endereço de internet";
    }
    return "o servidor recusou a conexão";
}

std::vector<std::byte> copy(const ByteWriter& packet) { return {packet.data().begin(), packet.data().end()}; }

} // namespace

Client::Client(PacketIo& io, const Address& server, ClientConfig config, Seconds now)
    : io_(io), server_(server), config_(std::move(config)), id_(randomId()),
      handshake_(crypto::Handshake::Side::Client, config_.identity, config_.password, prologue(config_.protocol, id_)),
      hello_(handshake_.write()), next_(copy(requestPacket(config_.protocol, id_))), started_(now) {}

Client::~Client() { close(); }

std::vector<Message> Client::receive(Seconds now) {
    std::vector<Message> messages;
    std::array<std::byte, kMaxPacketSize> buffer;
    Address from;
    while (state_ != State::Closed) {
        const auto size = io_.receive(from, buffer);
        if (!size) break;
        if (from != server_) continue;
        const std::span<const std::byte> packet = std::span(buffer).first(*size);
        ByteReader in(packet);
        const auto type = static_cast<PacketType>(in.u8());

        if (type == PacketType::Payload || type == PacketType::Disconnect) {
            if (!connection_) continue;
            const auto received = connection_->receive(packet, now, messages);
            if (received != Connection::Received::Nothing) state_ = State::Connected;
            if (received == Connection::Received::Goodbye) closeWith("o servidor encerrou a conexão");
            continue;
        }
        if (state_ != State::Connecting || in.u64() != id_ || in.failed()) continue;
        if (type == PacketType::Challenge && !connection_) {
            const Proof proof = readProof(in);
            if (in.failed()) continue;
            next_ = copy(helloPacket(id_, proof, hello_));
            challenged_ = now;
            lastHandshake_ = -1e9; // responde já
        } else if (type == PacketType::Reply && !connection_) {
            handleReply(in.bytes(in.remaining()), now);
        } else if (type == PacketType::Refused) {
            const uint8_t reason = in.u8();
            closeWith(explain(reason), reason == static_cast<uint8_t>(Refusal::Password) ? Problem::Password : Problem::Other);
        }
    }
    if (state_ == State::Connecting && now - started_ > kTimeout) closeWith("o servidor não respondeu");
    if (state_ == State::Connected && connection_->timedOut(now)) closeWith("a conexão caiu");
    return messages;
}

void Client::handleReply(std::span<const std::byte> message, Seconds now) {
    crypto::Handshake attempt = handshake_; // um pacote inventado não pode estragar o verdadeiro
    if (attempt.read(message) != crypto::Handshake::Result::Ok) return;
    if (!config_.expectedServer.empty() && crypto::fingerprint(attempt.peer()) != config_.expectedServer) {
        closeWith("a identificação do servidor não é a esperada; pode ser outro se passando por ele", Problem::WrongServer);
        return;
    }
    handshake_ = attempt;
    next_ = copy(handshakePacket(PacketType::Finish, id_, handshake_.write()));
    lastHandshake_ = -1e9;
    const auto [send, receive] = handshake_.ciphers();
    connection_.emplace(send, receive, now);
}

void Client::flush(Seconds now) {
    if (state_ == State::Connected) {
        connection_->flush(io_, server_, now);
    } else if (state_ == State::Connecting && now - lastHandshake_ >= kHandshakeInterval) {
        if (!connection_ && challenged_ && now - *challenged_ > kRestartAfter) {
            next_ = copy(requestPacket(config_.protocol, id_));
            challenged_.reset();
        }
        lastHandshake_ = now;
        io_.send(server_, next_);
    }
}

void Client::close() {
    if (connection_ && state_ != State::Closed)
        for (int i = 0; i < kDisconnectRepeats; ++i) io_.send(server_, connection_->goodbye());
    if (state_ != State::Closed) closeWith("desconectado", Problem::None);
}

Connection& Client::connection() {
    if (state_ != State::Connected) throw std::logic_error("não conectado");
    return *connection_;
}

void Client::closeWith(std::string reason, Problem problem) {
    state_ = State::Closed;
    closeReason_ = std::move(reason);
    problem_ = problem;
}

} // namespace eng::net
