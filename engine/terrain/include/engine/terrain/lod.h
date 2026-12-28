#pragma once
#include <engine/terrain/data.h>

#include <cstdint>
#include <vector>

namespace eng {

// Um pedaço a desenhar: TerrainData::kBlock quadrados por lado, cada um de 2^level quadrados do terreno.
struct TerrainPatch {
    uint32_t x = 0; // do primeiro quadrado do terreno
    uint32_t z = 0;
    uint32_t level = 0;
    HeightRange range;
};

// A partir desta parte do alcance de um nível, seus pontos vão deslizando para os do nível seguinte: assim, a troca
// não aparece e não sobram frestas entre níveis. O mesmo em shaders/terrain.slang.
inline constexpr float kMorphStart = 0.85f;

// Cobre o terreno com cada vez menos detalhe conforme a distância de eye, que é em relação ao centro. detail: até
// onde vai o nível 0; cada nível seguinte vai ao dobro. Precisa ser de, pelo menos, 96 quadrados.
void selectPatches(const TerrainData& terrain, Vec3 eye, float detail, std::vector<TerrainPatch>& patches);

} // namespace eng
