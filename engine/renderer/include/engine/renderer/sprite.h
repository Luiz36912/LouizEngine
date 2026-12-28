#pragma once
#include <engine/core/color.h>
#include <engine/core/math.h>

#include <cstdint>
#include <span>

namespace eng {

// Casas de um mapa de blocos. A cópia na GPU é feita no primeiro uso, vale enquanto revision for a mesma e some quando
// deixa de aparecer.
struct TileGrid {
    std::span<const uint16_t> cells; // bloco de cada casa, a partir de 1, em fileiras de baixo para cima; 0 = nada
    uint64_t revision = 0;           // nenhum outro conteúdo pode ter o mesmo
};

// Um retângulo virado para +Z que mostra um quadro de uma imagem, repetido, ou um mapa de blocos. São desenhados como os
// transparentes: do mais longe para o mais perto.
struct SpriteDraw {
    Vec3 position; // do centro
    Quat rotation;
    float width = 1;
    float height = 1;
    uint32_t texture = 0; // TextureHandle::id; 0 = só a cor
    Color8 color;         // o alfa é a opacidade
    float glow = 1;       // 1 = as cores da imagem; 0 = só a luz da cena
    uint32_t columns = 1; // da imagem
    uint32_t rows = 1;
    uint32_t frame = 0;   // a partir de 0; só sem grid
    float repeatX = 1;    // quantas vezes o quadro cabe no retângulo; com grid, o tamanho do mapa
    float repeatY = 1;
    TileGrid grid;
    bool flip = false;
    bool smooth = false;
    bool additive = false; // soma ao que está atrás, em vez de cobrir: fogo, clarões
    int32_t layer = 0; // entre os que estão à mesma distância, o maior fica na frente
};

} // namespace eng
