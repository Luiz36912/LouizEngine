#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eng::crypto {

using Key = std::array<std::byte, 32>;
using Tag = std::array<std::byte, 16>;

// Sorteio do sistema operacional, impossível de prever. Lança std::runtime_error.
void random(std::span<std::byte> out);
Key randomKey();

// Identidade de uma pessoa ou de um servidor. Quem conhece shared confere que está falando com
// quem tem secret; secret nunca sai do computador.
struct KeyPair {
    Key secret{};
    Key shared{};
};
KeyPair makeKeyPair();
KeyPair keyPairFrom(const Key& secret);

// Resumo de uma chave pública para mostrar, guardar e comparar: 32 dígitos hexadecimais.
std::string fingerprint(const Key& shared);
bool validFingerprint(std::string_view text);

std::string toHex(std::span<const std::byte> data);
std::optional<Key> keyFromHex(std::string_view text);

// Chave a partir de uma senha, lenta de propósito (dezenas de ms) para dificultar tentativas.
// context separa senhas iguais usadas em lugares diferentes. Senha vazia dá a chave zerada.
Key passwordKey(std::string_view password, std::string_view context);

// Só quem tem a chave consegue calcular ou conferir.
Tag sign(const Key& key, std::span<const std::byte> data);
bool equal(const Tag& a, const Tag& b); // o tempo gasto não revela onde diferem

// Cifra mensagens e detecta qualquer alteração (ChaCha20-Poly1305).
class Cipher {
public:
    explicit Cipher(const Key& key) : key_(key) {}

    // Acrescenta a out a mensagem cifrada, sizeof(Tag) bytes maior. number nunca pode se repetir
    // com a mesma chave. context não é cifrado nem enviado, mas precisa ser igual em open().
    void seal(uint64_t number, std::span<const std::byte> context, std::span<const std::byte> message,
              std::vector<std::byte>& out) const;
    // Vazio se foi alterada ou é de outra chave.
    std::optional<std::vector<std::byte>> open(uint64_t number, std::span<const std::byte> context,
                                               std::span<const std::byte> sealed) const;

private:
    Key key_;
};

} // namespace eng::crypto
