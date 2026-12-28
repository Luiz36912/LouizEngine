#include <engine/network/connection.h>

#include "protocol.h"

#include <algorithm>
#include <utility>
#include <stdexcept>

namespace eng::net {
namespace {

constexpr Seconds kKeepAlive = 0.1;
constexpr uint16_t kReliableWindow = 256; // mensagens confiáveis em trânsito
constexpr size_t kMaxReliableQueue = 8192;
constexpr size_t kOpenSize = 1 + 8; // tipo e número do pacote, à vista mas protegidos contra alteração
constexpr size_t kAcknowledgeSize = 2 + 8;
constexpr size_t kMessageHeader = 1 + 2 + 2;
constexpr size_t kMaxContent = kMaxPacketSize - kOpenSize - sizeof(crypto::Tag);
static_assert(kAcknowledgeSize + kMessageHeader + kMaxMessageSize <= kMaxContent);

enum class Kind : uint8_t { Unreliable, Reliable };

// Diferença entre contadores que dão a volta em 65536.
int16_t distance(uint16_t from, uint16_t to) { return static_cast<int16_t>(static_cast<uint16_t>(to - from)); }

std::vector<std::byte> sealPacket(PacketType type, uint64_t number, const crypto::Cipher& cipher,
                                 std::span<const std::byte> content) {
    ByteWriter start;
    start.u8(static_cast<uint8_t>(type));
    start.u64(number);
    std::vector<std::byte> packet;
    packet.reserve(kOpenSize + content.size() + sizeof(crypto::Tag));
    packet.assign(start.data().begin(), start.data().end());
    cipher.seal(number, start.data(), content, packet);
    return packet;
}

void checkSize(std::span<const std::byte> data) {
    if (data.size() > kMaxMessageSize) throw std::length_error("mensagem de rede grande demais");
}

} // namespace

void Connection::sendReliable(std::span<const std::byte> data) {
    checkSize(data);
    reliable_.push_back({nextReliable_++, {data.begin(), data.end()}});
}

void Connection::sendUnreliable(std::span<const std::byte> data, uint32_t tag) {
    checkSize(data);
    unreliable_.push_back({{data.begin(), data.end()}, tag});
}

std::vector<uint32_t> Connection::takeDelivered() { return std::exchange(delivered_, {}); }

bool Connection::timedOut(Seconds now) const { return now - lastReceived_ > patience_; }
bool Connection::overloaded() const { return reliable_.size() > kMaxReliableQueue; }

void Connection::flush(PacketIo& io, const Address& to, Seconds now) {
    const Seconds resendAfter = std::clamp(roundTrip_ * 1.5, 0.05, 1.0);
    size_t nextReliable = 0;
    // Uma mensagem fora da janela confundiria o outro lado sobre o que é antigo.
    const auto dueReliable = [&]() -> Reliable* {
        for (; nextReliable < std::min<size_t>(reliable_.size(), kReliableWindow); ++nextReliable)
            if (now - reliable_[nextReliable].sentAt >= resendAfter) return &reliable_[nextReliable];
        return nullptr;
    };

    while (!unreliable_.empty() || dueReliable() || acknowledgePending_ || now - lastSent_ >= kKeepAlive) {
        const uint64_t number = nextNumber_++;
        SentPacket& record = sent_[number % sent_.size()];
        record = {.pending = true, .number = number, .measured = false, .time = now, .reliable = {}, .tags = {}};

        ByteWriter packet;
        packet.u16(static_cast<uint16_t>(newestReceived_));
        packet.u64(receivedBits_);

        const auto fits = [&](const Message& data) {
            return packet.size() + kMessageHeader + data.size() <= kMaxContent;
        };
        for (Reliable* message = dueReliable(); message && fits(message->data); message = dueReliable()) {
            packet.u8(static_cast<uint8_t>(Kind::Reliable));
            packet.u16(message->id);
            packet.u16(static_cast<uint16_t>(message->data.size()));
            packet.bytes(message->data);
            message->sentAt = now;
            record.reliable.push_back(message->id);
        }
        while (!unreliable_.empty() && fits(unreliable_.front().data)) {
            const Unreliable& message = unreliable_.front();
            packet.u8(static_cast<uint8_t>(Kind::Unreliable));
            packet.u16(0);
            packet.u16(static_cast<uint16_t>(message.data.size()));
            packet.bytes(message.data);
            if (message.tag != 0) record.tags.push_back(message.tag);
            unreliable_.pop_front();
        }
        record.measured = packet.size() > kAcknowledgeSize;
        io.send(to, sealPacket(PacketType::Payload, number, send_, packet.data()));
        lastSent_ = now;
        acknowledgePending_ = false;
    }
}

std::vector<std::byte> Connection::goodbye() { return sealPacket(PacketType::Disconnect, nextNumber_++, send_, {}); }

Connection::Received Connection::receive(std::span<const std::byte> packet, Seconds now, std::vector<Message>& messages) {
    ByteReader start(packet);
    const auto type = static_cast<PacketType>(start.u8());
    const uint64_t number = start.u64();
    if (start.failed() || (type != PacketType::Payload && type != PacketType::Disconnect)) return Received::Nothing;
    if (alreadyReceived(number)) return Received::Nothing;
    const auto content = receive_.open(number, packet.first(kOpenSize), packet.subspan(kOpenSize));
    if (!content) return Received::Nothing;
    if (type == PacketType::Disconnect) return Received::Goodbye;

    ByteReader in(*content);
    const uint16_t acknowledged = in.u16();
    const uint64_t bits = in.u64();
    if (in.failed()) return Received::Nothing;

    // Confere o pacote inteiro antes de aceitar qualquer parte dele.
    struct Part {
        Kind kind;
        uint16_t id;
        std::span<const std::byte> data;
    };
    std::vector<Part> parts;
    while (in.remaining() > 0) {
        const uint8_t kind = in.u8();
        const uint16_t id = in.u16();
        const auto data = in.bytes(in.u16());
        if (in.failed() || kind > static_cast<uint8_t>(Kind::Reliable)) return Received::Nothing;
        parts.push_back({static_cast<Kind>(kind), id, data});
    }

    lastReceived_ = now;
    registerReceived(number);
    // Só vieram os 16 bits finais: vale o número mais recente que termina assim.
    const uint64_t last = nextNumber_ - 1;
    const uint64_t newest = last - static_cast<uint16_t>(static_cast<uint16_t>(last) - acknowledged);
    acknowledge(newest, now);
    for (uint64_t i = 0; i < 64; ++i)
        if (bits >> i & 1) acknowledge(newest - 1 - i, now);
    if (!parts.empty()) acknowledgePending_ = true; // só confirmações não pedem confirmação

    for (const Part& part : parts) {
        if (part.kind == Kind::Unreliable) {
            messages.emplace_back(part.data.begin(), part.data.end());
            continue;
        }
        const int16_t ahead = distance(expectedReliable_, part.id);
        if (ahead >= 0 && ahead < static_cast<int16_t>(kReliableWindow))
            early_.try_emplace(part.id, part.data.begin(), part.data.end());
    }
    for (auto next = early_.find(expectedReliable_); next != early_.end(); next = early_.find(expectedReliable_)) {
        messages.push_back(std::move(next->second));
        early_.erase(next);
        ++expectedReliable_;
    }
    return Received::Data;
}

void Connection::acknowledge(uint64_t number, Seconds now) {
    SentPacket& record = sent_[number % sent_.size()];
    if (!record.pending || record.number != number) return;
    record.pending = false;
    if (record.measured) roundTrip_ += (now - record.time - roundTrip_) * 0.1;
    delivered_.insert(delivered_.end(), record.tags.begin(), record.tags.end());
    for (const uint16_t id : record.reliable)
        std::erase_if(reliable_, [&](const Reliable& message) { return message.id == id; });
}

bool Connection::alreadyReceived(uint64_t number) const {
    if (number > newestReceived_) return false;
    const uint64_t age = newestReceived_ - number;
    return age == 0 || age > 64 || (receivedBits_ >> (age - 1) & 1);
}

void Connection::registerReceived(uint64_t number) {
    if (number > newestReceived_) {
        // Desloca o histórico; o que era o mais novo vira o bit ahead - 1.
        const uint64_t ahead = number - newestReceived_;
        receivedBits_ = ahead < 64 ? receivedBits_ << ahead : 0;
        if (ahead <= 64) receivedBits_ |= uint64_t{1} << (ahead - 1);
        newestReceived_ = number;
    } else {
        receivedBits_ |= uint64_t{1} << (newestReceived_ - number - 1);
    }
}

} // namespace eng::net
