#pragma once
#include <engine/terrain/data.h>

#include <cstdint>

namespace eng {

float noise(float x, float z, uint32_t seed); // ondas suaves de -1 a 1, com cerca de 1 de tamanho
float layeredNoise(float x, float z, uint32_t seed); // com detalhes cada vez menores; idem

struct HillOptions {
    float height = 12;    // do ponto mais baixo ao mais alto, mais ou menos
    float size = 80;      // de um morro a outro
    float clearing = 20;  // raio plano em volta do centro
    uint32_t seed = 1;
};
// Morros, com capim (planta 1) no que é pouco inclinado e árvores (planta 2) em manchas.
void raiseHills(TerrainData& terrain, const HillOptions& options);

} // namespace eng
