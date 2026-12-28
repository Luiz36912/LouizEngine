#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace eng {

inline constexpr size_t kBlockBytes = 16;
using Texels = std::array<std::array<uint8_t, 4>, 16>; // 4 x 4 pontos RGBA, por linhas

// Comprime um bloco no modo 6 do BC7: duas cores e 14 tons entre elas. Rápido, e bom para imagens grandes e suaves.
void encodeBc7(const Texels& texels, std::byte* block);

} // namespace eng
