#include <engine/core/base64.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace eng {
namespace {
constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr uint8_t kNone = 255;

constexpr std::array<uint8_t, 256> kValues = [] {
    std::array<uint8_t, 256> values{};
    values.fill(kNone);
    for (size_t i = 0; i < kDigits.size(); ++i) values[static_cast<uint8_t>(kDigits[i])] = static_cast<uint8_t>(i);
    return values;
}();
} // namespace

std::string toBase64(std::span<const std::byte> data) {
    std::string text((data.size() + 2) / 3 * 4, '=');
    char* out = text.data();
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t count = std::min<size_t>(data.size() - i, 3);
        uint32_t bits = 0;
        for (size_t k = 0; k < 3; ++k) bits = bits << 8 | (k < count ? std::to_integer<uint32_t>(data[i + k]) : 0);
        for (size_t k = 0; k <= count; ++k) out[k] = kDigits[bits >> (18 - 6 * k) & 63];
        out += 4;
    }
    return text;
}

std::optional<std::vector<std::byte>> fromBase64(std::string_view text) {
    if (text.size() % 4 != 0) return std::nullopt;
    size_t missing = 0;
    while (missing < 2 && !text.empty() && text.back() == '=') {
        text.remove_suffix(1);
        ++missing;
    }
    std::vector<std::byte> data;
    data.reserve(text.size() / 4 * 3 + 2);
    for (size_t i = 0; i < text.size(); i += 4) {
        const size_t count = std::min<size_t>(text.size() - i, 4);
        uint32_t bits = 0;
        for (size_t k = 0; k < 4; ++k) {
            const uint8_t value = k < count ? kValues[static_cast<uint8_t>(text[i + k])] : uint8_t{0};
            if (value == kNone) return std::nullopt;
            bits = bits << 6 | value;
        }
        for (size_t k = 0; k + 1 < count; ++k) data.push_back(static_cast<std::byte>(bits >> (16 - 8 * k)));
    }
    return data;
}

} // namespace eng
