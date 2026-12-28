#pragma once
#include <engine/tiles/data.h>

#include <string>
#include <string_view>

namespace eng {

inline constexpr const char* kTilesExtension = ".tiles";

// O conteúdo de um arquivo .tiles: um JSON, descrito em docs/2d.md.
std::string writeTiles(const TileMapData& map);
// Lança std::runtime_error se for inválido.
TileMapData readTiles(std::string_view text);

} // namespace eng
