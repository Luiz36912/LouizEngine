#pragma once
#include <engine/tiles/data.h>

#include <cstdint>
#include <vector>

namespace eng {

// Um retângulo de casas que barra do mesmo jeito. Rampas têm sempre uma casa.
struct TileBox {
    TileKind kind = TileKind::Solid;
    uint32_t x = 0, y = 0; // casa de baixo, à esquerda
    uint32_t width = 1, height = 1;

    bool operator==(const TileBox&) const = default;
};

// O que barra, com os blocos vizinhos juntos: menos peças para a física, e nenhuma emenda para tropeçar.
std::vector<TileBox> tileBoxes(const TileMapData& map);

} // namespace eng
