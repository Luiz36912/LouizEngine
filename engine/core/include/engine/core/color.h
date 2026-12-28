#pragma once
#include <cstdint>

namespace eng {

// Cor sRGB de 8 bits por canal, como nos editores de imagem.
struct Color8 {
    uint8_t r = 255, g = 255, b = 255, a = 255;

    constexpr uint32_t packed() const {
        return uint32_t{r} | uint32_t{g} << 8 | uint32_t{b} << 16 | uint32_t{a} << 24;
    }
    static constexpr Color8 fromPacked(uint32_t value) {
        return {static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value >> 16),
                static_cast<uint8_t>(value >> 24)};
    }
    bool operator==(const Color8&) const = default;
};

} // namespace eng
