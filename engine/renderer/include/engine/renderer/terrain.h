#pragma once
#include <engine/core/color.h>
#include <engine/core/math.h>
#include <engine/terrain/data.h>

#include <array>
#include <cstdint>
#include <span>

namespace eng {

// As texturas são TextureHandle::id; 0 = nenhuma.
struct GroundLayer {
    Color8 color;
    uint32_t texture = 0;
    uint32_t normalMap = 0; // dados, sem sRGB
};

struct GrassLook {
    uint32_t channel = 0; // TerrainData::plants(), de 0 a 3
    Color8 color;
    Color8 tipColor;
    float height = 0.5f;
    float width = 0.05f;
    float density = 14; // folhas por unidade quadrada
    float distance = 60;
    float sway = 1;
};

struct TerrainBatch {
    // Precisa existir até o fim de render(). A cópia na GPU é feita no primeiro uso, acompanha as mudanças e some
    // quando ele deixa de aparecer.
    const TerrainData* data = nullptr;
    Vec3 origin; // o centro, no mundo
    std::array<GroundLayer, TerrainData::kChannels> layers;
    float tile = 4; // tamanho de uma repetição das texturas
    float roughness = 0.95f;
    uint32_t cliff = 0;    // chão das partes íngremes, de 1 a 4; 0 = nenhum
    float cliffAngle = 0.7f; // radianos
    std::span<const GrassLook> grass;
};

} // namespace eng
