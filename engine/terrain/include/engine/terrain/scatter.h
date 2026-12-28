#pragma once
#include <engine/terrain/data.h>

#include <cstdint>
#include <vector>

namespace eng {

struct ScatterRule {
    uint32_t channel = 0; // TerrainData::plants(), de 0 a 3
    float spacing = 5;    // entre elas, onde está todo pintado
    float minSize = 0.8f;
    float maxSize = 1.3f;
    float maxSlope = 30; // graus
    float sink = 0;      // quanto entram no chão
    uint32_t seed = 1;

    bool operator==(const ScatterRule&) const = default;
};

struct PlantSpot {
    Vec3 position; // em relação ao centro do terreno
    float turn = 0; // radianos
    float size = 1;
};

// As plantas ficam em uma grade própria, cada uma deslocada ao acaso dentro da sua célula. O sorteio depende só dos
// dados: servidor e clientes as põem nos mesmos lugares, e pintar em um canto não muda o resto.
float scatterSpacing(const TerrainData& terrain, const ScatterRule& rule); // tamanho de uma célula, dentro dos limites
uint32_t scatterSide(const TerrainData& terrain, const ScatterRule& rule); // células por lado
// Acrescenta as das células de x0 a x1 e de z0 a z1, sem incluir as últimas.
void scatter(const TerrainData& terrain, const ScatterRule& rule, const GridRect& cells, std::vector<PlantSpot>& spots);

} // namespace eng
