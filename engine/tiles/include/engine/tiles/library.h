#pragma once
#include <engine/core/string_id.h>
#include <engine/tiles/data.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace eng {

using TilesPtr = std::shared_ptr<const TileMapData>;
// Mapa de um Tiles::asset; vazio se não existir.
using TilesSource = std::function<TilesPtr(StringId asset)>;

// Os mapas de blocos de um jogo: os arquivos .tiles da pasta assets.
class TilesLibrary {
public:
    TilesLibrary() = default;
    // Lê a pasta, que pode não existir. Lança std::runtime_error se algum arquivo for inválido.
    explicit TilesLibrary(const std::filesystem::path& assets);

    TilesPtr find(const std::string& name) const;
    TilesPtr find(StringId asset) const { return find(asset.text()); }
    void set(const std::string& name, TilesPtr map); // inclui ou troca
    uint64_t hash() const; // servidor e cliente precisam ter os mesmos

private:
    struct Entry {
        TilesPtr map;
        uint64_t hash = 0;
    };
    std::map<std::string, Entry> maps_;
};

} // namespace eng
