#include <engine/core/json.h>
#include <engine/tiles/file.h>

#include <array>
#include <charconv>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kVersion = 1;
// Os que não aparecem em nenhuma lista são sólidos.
constexpr std::array<std::pair<const char*, TileKind>, 4> kLists{{{"air", TileKind::Air},
                                                                  {"platform", TileKind::Platform},
                                                                  {"rampRight", TileKind::RampRight},
                                                                  {"rampLeft", TileKind::RampLeft}}};

// "0 0 3 3": o número do bloco de cada casa, da esquerda para a direita.
void readRow(const std::string& text, int y, TileMapData& map) {
    const char* at = text.data();
    const char* const end = at + text.size();
    for (int x = 0; x < static_cast<int>(map.width()); ++x) {
        while (at != end && *at == ' ') ++at;
        uint16_t tile = 0;
        const auto [next, error] = std::from_chars(at, end, tile);
        if (error != std::errc{} || tile > map.tiles()) throw std::runtime_error(std::format("casa {}, {} inválida", x, y));
        map.setTile(x, y, tile);
        at = next;
    }
    while (at != end && *at == ' ') ++at;
    if (at != end) throw std::runtime_error(std::format("a fileira {} tem casas demais", y));
}

} // namespace

std::string writeTiles(const TileMapData& map) {
    Json json = Json::object();
    json.set("version", kVersion);
    json.set("image", map.image());
    json.set("columns", map.columns());
    json.set("rows", map.rows());
    for (const auto& [name, kind] : kLists) {
        Json list = Json::array();
        for (uint32_t tile = 1; tile <= map.tiles(); ++tile)
            if (map.kindOf(static_cast<uint16_t>(tile)) == kind) list.push(tile);
        if (!list.items().empty()) json.set(name, std::move(list));
    }
    json.set("width", map.width());
    json.set("height", map.height());
    Json cells = Json::array(); // a de cima primeiro, como se vê
    for (int y = static_cast<int>(map.height()) - 1; y >= 0; --y) {
        std::string row;
        for (int x = 0; x < static_cast<int>(map.width()); ++x) {
            if (x > 0) row += ' ';
            row += std::to_string(map.tile(x, y));
        }
        cells.push(std::move(row));
    }
    json.set("cells", std::move(cells));
    return json.dump();
}

TileMapData readTiles(std::string_view text) {
    const Json json = Json::parse(text);
    if (json.at("version").unsignedInteger() != kVersion) throw std::runtime_error("mapa de outra versão da engine");
    try {
        TileMapData map(json.at("width").unsignedInteger(), json.at("height").unsignedInteger(), json.at("image").string(),
                        json.at("columns").unsignedInteger(), json.at("rows").unsignedInteger());
        for (const auto& [name, kind] : kLists) {
            const Json* list = json.find(name);
            if (!list) continue;
            for (const Json& tile : list->items()) {
                const uint32_t number = tile.unsignedInteger();
                if (number < 1 || number > map.tiles()) throw std::runtime_error(std::format("{}: não existe o bloco {}", name, number));
                map.setKind(static_cast<uint16_t>(number), kind);
            }
        }
        const std::span<const Json> cells = json.at("cells").items();
        if (cells.size() != map.height()) throw std::runtime_error("o número de fileiras não é o de height");
        for (size_t i = 0; i < cells.size(); ++i) readRow(cells[i].string(), static_cast<int>(cells.size() - 1 - i), map);
        return map;
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }
}

} // namespace eng
