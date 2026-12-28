#include <engine/crypto/handshake.h>

#include "bytes.h"

#include <monocypher.h>

#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string_view>

// Os nomes entre parênteses são os da especificação do Noise, revisão 34.
namespace eng::crypto {
namespace {

constexpr std::string_view kProtocol = "Noise_XXpsk3_25519_ChaChaPoly_BLAKE2b";
constexpr size_t kSealedKey = sizeof(Key) + sizeof(Tag);
constexpr size_t kFirstSize = sizeof(Key) + sizeof(Tag);
constexpr size_t kSecondSize = sizeof(Key) + kSealedKey + sizeof(Tag);
constexpr size_t kThirdSize = kSealedKey + sizeof(Tag);

using Hash = std::array<std::byte, 64>;

Hash hashOf(std::initializer_list<std::span<const std::byte>> parts) {
    Hash out;
    crypto_blake2b_ctx state;
    crypto_blake2b_init(&state, out.size());
    for (const auto part : parts) crypto_blake2b_update(&state, raw(part), part.size());
    crypto_blake2b_final(&state, raw(out));
    return out;
}

// HMAC (RFC 2104) com BLAKE2b, que usa blocos de 128 bytes.
Hash hmac(const Hash& key, std::initializer_list<std::span<const std::byte>> parts) {
    std::array<std::byte, 128> inner, outer;
    inner.fill(std::byte{0x36});
    outer.fill(std::byte{0x5C});
    for (size_t i = 0; i < key.size(); ++i) {
        inner[i] ^= key[i];
        outer[i] ^= key[i];
    }
    std::vector<std::byte> data(inner.begin(), inner.end());
    for (const auto part : parts) data.insert(data.end(), part.begin(), part.end());
    const Hash first = hashOf({data});
    crypto_wipe(data.data(), data.size());
    return hashOf({outer, first});
}

// HKDF do Noise, com até três saídas.
std::array<Hash, 3> derive(const Hash& chain, std::span<const std::byte> data) {
    const Hash secret = hmac(chain, {data});
    constexpr std::array<std::byte, 3> kNumbers{std::byte{1}, std::byte{2}, std::byte{3}};
    std::array<Hash, 3> out;
    out[0] = hmac(secret, {std::span(kNumbers).subspan(0, 1)});
    out[1] = hmac(secret, {out[0], std::span(kNumbers).subspan(1, 1)});
    out[2] = hmac(secret, {out[1], std::span(kNumbers).subspan(2, 1)});
    return out;
}

Key firstHalf(const Hash& hash) {
    Key key;
    std::copy_n(hash.begin(), key.size(), key.begin());
    return key;
}

Key toKey(std::span<const std::byte> data) {
    Key key;
    std::ranges::copy(data.first(key.size()), key.begin());
    return key;
}

} // namespace

Handshake::Handshake(Side side, const KeyPair& self, const Key& password, std::span<const std::byte> prologue,
                     const std::optional<KeyPair>& ephemeral)
    : side_(side), self_(self), ephemeral_(ephemeral ? *ephemeral : makeKeyPair()), password_(password) {
    std::ranges::copy(std::as_bytes(std::span(kProtocol)), hash_.begin());
    chain_ = hash_;
    mixHash(prologue);
}

Handshake::~Handshake() {
    for (Key* key : {&self_.secret, &ephemeral_.secret, &password_, &key_}) crypto_wipe(key->data(), key->size());
    crypto_wipe(chain_.data(), chain_.size());
}

std::vector<std::byte> Handshake::write() {
    if (finished() || (step_ % 2 == 0) != (side_ == Side::Client)) throw std::logic_error("aperto de mão fora da vez");
    std::vector<std::byte> out;
    if (step_ < 2) { // e
        out.assign(ephemeral_.shared.begin(), ephemeral_.shared.end());
        mixHash(ephemeral_.shared);
        mixKey(ephemeral_.shared);
    }
    if (step_ == 1) { // ee, s, es
        static_cast<void>(mixShared(ephemeral_.secret, peerEphemeral_)); // já conferida em read()
        seal(self_.shared, out);
        static_cast<void>(mixShared(self_.secret, peerEphemeral_));
    } else if (step_ == 2) { // s, se, psk
        seal(self_.shared, out);
        static_cast<void>(mixShared(self_.secret, peerEphemeral_));
        mixPassword();
    }
    seal({}, out); // sem dados: só a prova
    ++step_;
    return out;
}

Handshake::Result Handshake::read(std::span<const std::byte> message) {
    if (finished() || (step_ % 2 == 0) != (side_ == Side::Server)) return Result::Invalid;
    constexpr std::array<size_t, 3> kSizes{kFirstSize, kSecondSize, kThirdSize};
    if (message.size() != kSizes[static_cast<size_t>(step_)]) return Result::Invalid;
    if (step_ < 2) { // e
        peerEphemeral_ = toKey(message);
        message = message.subspan(sizeof(Key));
        Key probe; // recusa já uma chave que daria sempre o mesmo resultado
        crypto_x25519(raw(probe), raw(ephemeral_.secret), raw(peerEphemeral_));
        if (probe == Key{}) return Result::Invalid;
        crypto_wipe(probe.data(), probe.size());
        mixHash(peerEphemeral_);
        mixKey(peerEphemeral_);
    }
    if (step_ > 0) {
        if (step_ == 1 && !mixShared(ephemeral_.secret, peerEphemeral_)) return Result::Invalid; // ee
        const auto shared = open(message.first(kSealedKey)); // s
        if (!shared) return Result::Invalid;
        peer_ = toKey(*shared);
        message = message.subspan(kSealedKey);
        if (!mixShared(ephemeral_.secret, peer_)) return Result::Invalid; // es ou se
        if (step_ == 2) mixPassword();
    }
    if (!open(message)) return step_ == 2 ? Result::WrongPassword : Result::Invalid;
    ++step_;
    return Result::Ok;
}

std::pair<Cipher, Cipher> Handshake::ciphers() const {
    if (!finished()) throw std::logic_error("aperto de mão incompleto");
    const auto keys = derive(chain_, {}); // Split()
    const Cipher client(firstHalf(keys[0])), server(firstHalf(keys[1]));
    return side_ == Side::Client ? std::pair(client, server) : std::pair(server, client);
}

void Handshake::mixHash(std::span<const std::byte> data) { hash_ = hashOf({hash_, data}); }

void Handshake::mixKey(std::span<const std::byte> data) {
    const auto keys = derive(chain_, data);
    chain_ = keys[0];
    key_ = firstHalf(keys[1]);
    number_ = 0;
}

void Handshake::mixPassword() { // MixKeyAndHash()
    const auto keys = derive(chain_, password_);
    chain_ = keys[0];
    mixHash(keys[1]);
    key_ = firstHalf(keys[2]);
    number_ = 0;
}

bool Handshake::mixShared(const Key& secret, const Key& shared) {
    Key result;
    crypto_x25519(raw(result), raw(secret), raw(shared));
    if (result == Key{}) return false;
    mixKey(result);
    crypto_wipe(result.data(), result.size());
    return true;
}

void Handshake::seal(std::span<const std::byte> data, std::vector<std::byte>& out) { // EncryptAndHash()
    const size_t start = out.size();
    Cipher(key_).seal(number_++, hash_, data, out);
    mixHash(std::span(out).subspan(start));
}

std::optional<std::vector<std::byte>> Handshake::open(std::span<const std::byte> sealed) { // DecryptAndHash()
    auto data = Cipher(key_).open(number_++, hash_, sealed);
    mixHash(sealed);
    return data;
}

} // namespace eng::crypto
