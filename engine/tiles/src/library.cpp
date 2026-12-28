#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/tiles/file.h>
#include <engine/tiles/library.h>

#include <format>
#include <stdexcept>
#include <utility>

namespace eng {

TilesLibrary::TilesLibrary(const std::filesystem::path& assets) {
    for (const std::string& name : filesIn(assets, kTilesExtension)) {
        try {
            const auto map = std::make_shared<const TileMapData>(readTiles(readTextFile(assets / fromUtf8(name))));
            maps_[name] = {map, hashText(writeTiles(*map))}; // igual com quebras de linha Windows ou Linux
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("assets/{}: {}", name, error.what()));
        }
    }
}

TilesPtr TilesLibrary::find(const std::string& name) const {
    const auto found = maps_.find(name);
    return found == maps_.end() ? nullptr : found->second.map;
}

void TilesLibrary::set(const std::string& name, TilesPtr map) {
    const uint64_t hash = map ? hashText(writeTiles(*map)) : 0;
    maps_[name] = {std::move(map), hash};
}

uint64_t TilesLibrary::hash() const {
    uint64_t result = 0;
    for (const auto& [name, entry] : maps_) result = hashText(name, result * 31 + entry.hash);
    return result;
}

} // namespace eng
