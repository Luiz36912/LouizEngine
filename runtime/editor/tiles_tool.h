#pragma once
#include "asset_list.h"
#include "overlay.h"
#include "workspace.h"

#include <engine/ecs/world.h>
#include <engine/scene_renderer/scene_renderer.h>
#include <engine/tiles/data.h>

#include <imgui.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace eng {

// Pinta os mapas de blocos da cena. Cada passada vira um passo do histórico.
class TilesTool {
public:
    void panel(Workspace& workspace, SceneRenderer& renderer, const AssetList& assets); // dentro da janela "Blocos"

    bool active() const { return mode_ != Mode::None; } // o clique na cena é do pincel
    bool painting() const { return stroke_.has_value(); }
    void release() { mode_ = Mode::None; }
    void reset(); // o projeto ou o arquivo mudou

    // Sobre a imagem da cena, uma vez por quadro.
    void use(Workspace& workspace, const Projection& view, ImDrawList& list, bool hovered);

private:
    enum class Mode { None, Paint, Fill, Erase };
    struct Cell {
        int x = 0;
        int y = 0;
        bool operator==(const Cell&) const = default;
    };
    struct Change {
        Cell cell;
        uint16_t before = 0;
        uint16_t after = 0;
    };
    struct Stroke { // do apertar ao soltar o botão
        std::shared_ptr<TileMapData> data;
        Mode mode = Mode::None;
        Cell first;
        Cell last;
        std::vector<Change> changes;
    };

    void palette(const TileMapData& map, uint32_t texture);
    void sheet(Workspace& workspace, StringId asset, const TileMapData& map, const AssetList& assets);
    uint16_t brushAt(const TileMapData& map, int column, int row) const; // do pedaço escolhido, que se repete
    void put(Cell cell, uint16_t tile);
    void stamp(Cell at);
    void finish(Workspace& workspace);

    Mode mode_ = Mode::None;
    // Blocos escolhidos na imagem: um retângulo de colunas e fileiras.
    int column_ = 0;
    int row_ = 0;
    int across_ = 1;
    int down_ = 1;
    std::optional<ImVec2> picking_; // onde a escolha começou, em blocos
    int width_ = 0;                 // digitados, até aplicar
    int height_ = 0;
    uint64_t sizeOf_ = 0; // TileMapData::revision() de onde vieram
    std::optional<Stroke> stroke_;
};

// O mapa da seleção ou, sem ele, o primeiro da cena. Inválida se não houver.
Entity chosenTiles(Workspace& workspace);

} // namespace eng
