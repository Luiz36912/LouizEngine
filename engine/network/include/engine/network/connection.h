#pragma once
#include <engine/core/bytes.h>
#include <engine/crypto/crypto.h>
#include <engine/network/packet_io.h>

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <vector>

namespace eng::net {

// Tempo em segundos, de qualquer origem que só avance.
using Seconds = double;

using Message = std::vector<std::byte>;

// Maior mensagem aceita; dados maiores devem ser divididos por quem envia.
inline constexpr size_t kMaxMessageSize = 1150;

// Um lado de uma conexão estabelecida e cifrada. Só transforma mensagens em pacotes e
// vice-versa; quem envia e recebe pela rede é Client ou Server.
class Connection {
public:
    Connection(const crypto::Cipher& send, const crypto::Cipher& receive, Seconds now)
        : send_(send), receive_(receive), lastReceived_(now), lastSent_(now) {}

    // Chega sempre, uma vez e em ordem. Lança std::length_error se for grande demais.
    void sendReliable(std::span<const std::byte> data);

    // Pode se perder ou chegar fora de ordem, mas nunca repetida. Se tag não for 0,
    // ela aparece em takeDelivered() quando o outro lado confirmar.
    void sendUnreliable(std::span<const std::byte> data, uint32_t tag = 0);

    // Tags confirmadas desde a última chamada.
    std::vector<uint32_t> takeDelivered();

    // ---- uso de Client e Server
    // Envia o que estiver na fila, reenvios e confirmações pendentes.
    void flush(PacketIo& io, const Address& to, Seconds now);
    enum class Received { Nothing, Data, Goodbye };
    // Um pacote inteiro, Payload ou Disconnect. Alterado, repetido ou de outra conexão dá Nothing.
    Received receive(std::span<const std::byte> packet, Seconds now, std::vector<Message>& messages);
    std::vector<std::byte> goodbye(); // pacote Disconnect

    // Quanto tempo sem notícias do outro lado até considerar que ele caiu. Quem está carregando algo demorado fica calado.
    static constexpr Seconds kUsualPatience = 8;
    void setPatience(Seconds patience) { patience_ = patience; }
    bool timedOut(Seconds now) const;
    bool overloaded() const; // o outro lado parou de confirmar mensagens confiáveis
    size_t waiting() const { return reliable_.size(); } // mensagens confiáveis ainda sem confirmação
    Seconds roundTrip() const { return roundTrip_; }

private:
    struct Unreliable {
        Message data;
        uint32_t tag = 0;
    };
    struct Reliable {
        uint16_t id = 0;
        Message data;
        Seconds sentAt = -1e9;
    };
    struct SentPacket {
        bool pending = false; // enviado e ainda sem confirmação
        uint64_t number = 0;
        bool measured = false; // pacotes só de confirmação são respondidos sem pressa
        Seconds time = 0;
        std::vector<uint16_t> reliable;
        std::vector<uint32_t> tags;
    };

    void acknowledge(uint64_t number, Seconds now);
    bool alreadyReceived(uint64_t number) const; // ou velho demais para saber
    void registerReceived(uint64_t number);

    crypto::Cipher send_;
    crypto::Cipher receive_;
    Seconds lastReceived_;
    Seconds lastSent_;
    Seconds patience_ = kUsualPatience;
    Seconds roundTrip_ = 0.1;
    bool acknowledgePending_ = true; // o primeiro pacote confirma a conexão

    uint64_t nextNumber_ = 1; // nunca dá a volta: repetir um número quebraria a cifra
    std::array<SentPacket, 512> sent_{};
    std::deque<Unreliable> unreliable_;
    std::deque<Reliable> reliable_; // sem confirmação ainda, em ordem
    uint16_t nextReliable_ = 0;
    std::vector<uint32_t> delivered_;

    uint64_t newestReceived_ = 0;
    uint64_t receivedBits_ = 0; // bit n = recebido newestReceived_ - 1 - n
    uint16_t expectedReliable_ = 0;
    std::map<uint16_t, Message> early_; // confiáveis que chegaram antes da vez
};

} // namespace eng::net
