#include <engine/crypto/crypto.h>

#include "bytes.h"

#include <monocypher.h>

#include <algorithm>
#include <memory>

namespace eng::crypto {
namespace {

constexpr size_t kFingerprintSize = 16;

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// O número da mensagem no formato da RFC 8439: 4 bytes zerados e 8 em little-endian.
std::array<uint8_t, 12> nonce(uint64_t number) {
    std::array<uint8_t, 12> out{};
    for (size_t i = 0; i < 8; ++i) out[4 + i] = static_cast<uint8_t>(number >> (8 * i));
    return out;
}

} // namespace

Key randomKey() {
    Key key;
    random(key);
    return key;
}

KeyPair makeKeyPair() { return keyPairFrom(randomKey()); }

KeyPair keyPairFrom(const Key& secret) {
    KeyPair pair{secret, {}};
    crypto_x25519_public_key(raw(pair.shared), raw(pair.secret));
    return pair;
}

std::string fingerprint(const Key& shared) {
    std::array<std::byte, kFingerprintSize> hash{};
    crypto_blake2b(raw(hash), hash.size(), raw(shared), shared.size());
    return toHex(hash);
}

bool validFingerprint(std::string_view text) {
    return text.size() == kFingerprintSize * 2 && std::ranges::all_of(text, [](char c) { return hexDigit(c) >= 0; });
}

std::string toHex(std::span<const std::byte> data) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out;
    for (const std::byte value : data) {
        out += kDigits[std::to_integer<size_t>(value >> 4)];
        out += kDigits[std::to_integer<size_t>(value & std::byte{15})];
    }
    return out;
}

std::optional<Key> keyFromHex(std::string_view text) {
    Key key;
    if (text.size() != key.size() * 2) return std::nullopt;
    for (size_t i = 0; i < key.size(); ++i) {
        const int high = hexDigit(text[i * 2]), low = hexDigit(text[i * 2 + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        key[i] = static_cast<std::byte>(high * 16 + low);
    }
    return key;
}

Key passwordKey(std::string_view password, std::string_view context) {
    Key key{};
    if (password.empty()) return key;
    std::array<std::byte, 16> salt{};
    crypto_blake2b(raw(salt), salt.size(), reinterpret_cast<const uint8_t*>(context.data()), context.size());
    constexpr uint32_t kBlocks = 16 * 1024; // de 1 KB
    const auto work = std::make_unique_for_overwrite<uint64_t[]>(size_t{kBlocks} * 1024 / sizeof(uint64_t));
    const crypto_argon2_config config{.algorithm = CRYPTO_ARGON2_ID, .nb_blocks = kBlocks, .nb_passes = 3, .nb_lanes = 1};
    const crypto_argon2_inputs inputs{.pass = reinterpret_cast<const uint8_t*>(password.data()),
                                      .salt = raw(salt),
                                      .pass_size = static_cast<uint32_t>(password.size()),
                                      .salt_size = static_cast<uint32_t>(salt.size())};
    crypto_argon2(raw(key), static_cast<uint32_t>(key.size()), work.get(), config, inputs, crypto_argon2_no_extras);
    return key;
}

Tag sign(const Key& key, std::span<const std::byte> data) {
    Tag tag{};
    crypto_blake2b_keyed(raw(tag), tag.size(), raw(key), key.size(), raw(data), data.size());
    return tag;
}

bool equal(const Tag& a, const Tag& b) { return crypto_verify16(raw(a), raw(b)) == 0; }

void Cipher::seal(uint64_t number, std::span<const std::byte> context, std::span<const std::byte> message,
                  std::vector<std::byte>& out) const {
    const size_t start = out.size();
    out.resize(start + message.size() + sizeof(Tag));
    const std::span<std::byte> sealed = std::span(out).subspan(start);
    crypto_aead_ctx state;
    crypto_aead_init_ietf(&state, raw(key_), nonce(number).data());
    crypto_aead_write(&state, raw(sealed), raw(sealed.subspan(message.size())), raw(context), context.size(), raw(message),
                      message.size());
    crypto_wipe(&state, sizeof(state));
}

std::optional<std::vector<std::byte>> Cipher::open(uint64_t number, std::span<const std::byte> context,
                                                   std::span<const std::byte> sealed) const {
    if (sealed.size() < sizeof(Tag)) return std::nullopt;
    std::vector<std::byte> message(sealed.size() - sizeof(Tag));
    crypto_aead_ctx state;
    crypto_aead_init_ietf(&state, raw(key_), nonce(number).data());
    const int error = crypto_aead_read(&state, raw(message), raw(sealed.subspan(message.size())), raw(context),
                                       context.size(), raw(sealed), message.size());
    crypto_wipe(&state, sizeof(state));
    if (error) return std::nullopt;
    return message;
}

} // namespace eng::crypto
