#pragma once
#include <engine/core/types.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace eng {

struct ImageData {
    Extent2D size;
    std::vector<std::byte> rgba; // sRGB, 4 bytes por pixel, linhas de cima para baixo
};

// Imagem de cor já no formato da placa de vídeo: BC7, um byte por pixel.
struct PackedImage {
    Extent2D size;
    uint32_t mips = 0;             // a imagem e as versões reduzidas, cada uma com metade da anterior
    std::vector<std::byte> blocks; // da maior para a menor; 16 bytes por bloco de 4 x 4 pontos
};

} // namespace eng
