#pragma once
#include <engine/core/string_id.h>
#include <engine/terrain/data.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace eng {

using TerrainPtr = std::shared_ptr<const TerrainData>;
// Terreno de um Terrain::asset; vazio se não existir.
using TerrainSource = std::function<TerrainPtr(StringId asset)>;

// Os terrenos de um jogo: os arquivos .terrain da pasta assets.
class TerrainLibrary {
public:
    TerrainLibrary() = default;
    // Lê a pasta, que pode não existir. Lança std::runtime_error se algum arquivo for inválido.
    explicit TerrainLibrary(const std::filesystem::path& assets);

    TerrainPtr find(const std::string& name) const;
    TerrainPtr find(StringId asset) const { return find(asset.text()); }
    void set(const std::string& name, TerrainPtr terrain); // inclui ou troca
    uint64_t hash() const; // servidor e cliente precisam ter os mesmos

private:
    struct Entry {
        TerrainPtr terrain;
        uint64_t hash = 0;
    };
    std::map<std::string, Entry> terrains_;
};

} // namespace eng
