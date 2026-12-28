#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/terrain/file.h>
#include <engine/terrain/library.h>

#include <cstddef>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eng {

TerrainLibrary::TerrainLibrary(const std::filesystem::path& assets) {
    for (const std::string& name : filesIn(assets, kTerrainExtension)) {
        const std::vector<std::byte> data = readFile(assets / fromUtf8(name));
        try {
            terrains_[name] = {std::make_shared<const TerrainData>(readTerrain(data)), hashBytes(data)};
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("assets/{}: {}", name, error.what()));
        }
    }
}

TerrainPtr TerrainLibrary::find(const std::string& name) const {
    const auto found = terrains_.find(name);
    return found == terrains_.end() ? nullptr : found->second.terrain;
}

void TerrainLibrary::set(const std::string& name, TerrainPtr terrain) {
    const uint64_t hash = terrain ? terrain->revision() : 0;
    terrains_[name] = {std::move(terrain), hash};
}

uint64_t TerrainLibrary::hash() const {
    uint64_t result = 0;
    for (const auto& [name, entry] : terrains_) result = hashText(name, result * 31 + entry.hash);
    return result;
}

} // namespace eng
