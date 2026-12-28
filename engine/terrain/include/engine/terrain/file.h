#pragma once
#include <engine/terrain/data.h>

#include <cstddef>
#include <span>
#include <vector>

namespace eng {

inline constexpr const char* kTerrainExtension = ".terrain";

// O conteúdo de um arquivo .terrain. O formato está em docs/terreno.md.
std::vector<std::byte> writeTerrain(const TerrainData& terrain);
// Lança std::runtime_error se for inválido.
TerrainData readTerrain(std::span<const std::byte> data);

} // namespace eng
