#pragma once
#include <engine/terrain/data.h>

#include <cstdint>
#include <vector>

namespace eng {

enum class BrushKind {
    Raise,   // ergue ou, ao contrário, abaixa
    Flatten, // leva para a altura level
    Smooth,  // alisa
    Roughen, // cria ondulações
    Ground,  // pinta o chão channel
    Plant,   // semeia a planta channel ou, ao contrário, tira
};

struct Brush {
    BrushKind kind = BrushKind::Raise;
    float radius = 8;
    float strength = 0.5f; // de 0 a 1
    uint32_t channel = 0;  // de 0 a 3
    bool reverse = false;
    float level = 0;
};

// Passa o pincel por um instante em volta de um ponto e devolve o que mudou.
GridRect paint(TerrainData& terrain, const Brush& brush, float x, float z, float seconds);

// Um pedaço de terreno guardado, para desfazer.
struct TerrainPiece {
    GridRect area;
    std::vector<float> heights;
    std::vector<TerrainData::Channels> ground;
    std::vector<TerrainData::Channels> plants;
};
TerrainPiece copyPiece(const TerrainData& terrain, const GridRect& area);
void pastePiece(TerrainData& terrain, const TerrainPiece& piece);

} // namespace eng
