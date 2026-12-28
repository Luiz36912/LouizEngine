#pragma once
#include <engine/crypto/crypto.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace eng::crypto {

// Combina uma chave nova para cada conexão e prova a identidade dos dois lados, no padrão
// Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b (noiseprotocol.org). São três mensagens:
//   cliente -> servidor -> cliente
// Quem observa não descobre a chave nem quem são os dois lados, mesmo que um segredo vaze depois.
// Um intermediário não consegue se passar pelo cliente para o servidor de verdade.
class Handshake {
public:
    enum class Side { Client, Server };
    enum class Result { Ok, Invalid, WrongPassword }; // WrongPassword só no servidor

    // password: de passwordKey(), igual dos dois lados. prologue: dados públicos que os dois já
    // conhecem e que também precisam ser iguais. ephemeral: só para testes.
    Handshake(Side side, const KeyPair& self, const Key& password, std::span<const std::byte> prologue,
              const std::optional<KeyPair>& ephemeral = {});
    ~Handshake();
    Handshake(const Handshake&) = default;
    Handshake& operator=(const Handshake&) = default;

    // A próxima mensagem deste lado. Fora da vez lança std::logic_error.
    std::vector<std::byte> write();
    // Depois de um erro o objeto não serve mais: para tolerar lixo, tente em uma cópia.
    Result read(std::span<const std::byte> message);

    bool finished() const { return step_ == 3; }
    const Key& peer() const { return peer_; } // chave pública do outro lado, já provada
    std::pair<Cipher, Cipher> ciphers() const; // para enviar e para receber; depois de finished()

private:
    using Hash = std::array<std::byte, 64>;

    void mixHash(std::span<const std::byte> data);
    void mixKey(std::span<const std::byte> data);
    void mixPassword();
    bool mixShared(const Key& secret, const Key& shared); // false se a chave recebida for degenerada
    void seal(std::span<const std::byte> data, std::vector<std::byte>& out);
    std::optional<std::vector<std::byte>> open(std::span<const std::byte> sealed);

    Side side_;
    KeyPair self_;
    KeyPair ephemeral_;
    Key password_;
    Key peer_{};
    Key peerEphemeral_{};
    Hash hash_{};
    Hash chain_{};
    Key key_{};
    uint64_t number_ = 0;
    int step_ = 0; // mensagens já trocadas
};

} // namespace eng::crypto
