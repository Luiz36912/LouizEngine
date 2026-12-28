#pragma once
#include <engine/core/bytes.h>
#include <engine/crypto/crypto.h>
#include <engine/network/address.h>
#include <engine/network/packet_io.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace eng::net {

// Todo pacote começa por um destes bytes. "id" é sorteado pelo cliente a cada conexão.
//   cliente -> servidor   Request    protocolo, id, enchimento
//   servidor -> cliente   Challenge  id e um comprovante do endereço (Proof)
//   cliente -> servidor   Hello      id, o comprovante de volta e a 1ª mensagem do aperto de mão
//   servidor -> cliente   Reply      id e a 2ª
//   cliente -> servidor   Finish     id e a 3ª
//   servidor -> cliente   Refused    id e o motivo
//   ambos                 Payload    número do pacote e, cifrados, confirmações e mensagens
//   ambos                 Disconnect número do pacote e a assinatura
// Até o Hello com o comprovante certo o servidor não guarda nem calcula nada: pacotes com endereço de
// origem falso não custam memória nem processamento. O resto é de crypto::Handshake.
enum class PacketType : uint8_t { Request = 0xE1, Challenge, Hello, Reply, Finish, Refused, Payload, Disconnect };

enum class Refusal : uint8_t { Full = 1, Incompatible, Password, Crowded };

inline constexpr size_t kRequestSize = 64; // maior que a resposta, para não servir de amplificador
inline constexpr double kHandshakeInterval = 0.2;
inline constexpr double kTimeout = 8.0;
inline constexpr int kDisconnectRepeats = 4; // sem confirmação, então repete

// Mostra que o cliente recebe o que é enviado ao endereço dele.
struct Proof {
    uint32_t period = 0;
    crypto::Tag tag{};
};

uint64_t randomId();
std::vector<std::byte> prologue(uint64_t protocol, uint64_t id); // de crypto::Handshake

ByteWriter requestPacket(uint64_t protocol, uint64_t id);
ByteWriter challengePacket(uint64_t id, const Proof& proof);
ByteWriter helloPacket(uint64_t id, const Proof& proof, std::span<const std::byte> handshake);
ByteWriter handshakePacket(PacketType type, uint64_t id, std::span<const std::byte> handshake); // Reply e Finish
ByteWriter refusedPacket(uint64_t id, Refusal reason);
Proof readProof(ByteReader& in);

} // namespace eng::net
