#pragma once
#include <engine/assets/mesh.h>

#include <cstdint>
#include <span>
#include <vector>

namespace eng {

struct Shard {
    std::vector<MeshData> outside; // da superfície original, um por malha recebida; pode haver vazias
    MeshData inside;               // as faces novas
    Vec3 center;                   // na malha inteira; os vértices acima são em relação a ele
    float volume = 0;
};

// Parte em até pieces pedaços o objeto formado por estas malhas, já multiplicadas por scale. Os mesmos dados dão sempre
// os mesmos pedaços. Malhas fechadas ficam com pedaços fechados; as abertas, com cascas.
std::vector<Shard> shatter(std::span<const MeshData> meshes, Vec3 scale, uint32_t pieces, uint32_t seed = 1);

} // namespace eng
