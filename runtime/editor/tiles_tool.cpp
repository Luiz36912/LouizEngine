#include "tiles_tool.h"

#include "part_preview.h"

#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_edit/ray.h>
#include <engine/ui/ui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
#include <utility>

namespace eng {
namespace {

constexpr ImU32 kChosenColor = IM_COL32(255, 160, 40, 255);

struct KindLabel {
    TileKind kind;
    const char* label;
    const char* mark; // sobre o bloco, na imagem
};
constexpr std::array<KindLabel, kTileKinds> kKinds{{{TileKind::Solid, "Barra", nullptr},
                                                    {TileKind::Air, "Só enfeite", "o"},
                                                    {TileKind::Platform, "Barra só por cima", "-"},
                                                    {TileKind::RampRight, "Rampa que sobe para a direita", "/"},
                                                    {TileKind::RampLeft, "Rampa que sobe para a esquerda", "\\"}}};

// Muda o mapa inteiro de uma vez, com volta no histórico.
void change(Workspace& workspace, StringId asset, const char* label, std::function<void(TileMapData&)> action) {
    workspace.later([&workspace, asset, label, action = std::move(action)] {
        const std::shared_ptr<TileMapData> data = workspace.editTiles(asset);
        const auto before = std::make_shared<const TileMapData>(*data);
        action(*data);
        if (data->revision() == before->revision()) return;
        const auto after = std::make_shared<const TileMapData>(*data);
        workspace.document.record(label, [data, before, after](bool forward) { *data = forward ? *after : *before; });
    });
}

} // namespace

Entity chosenTiles(Workspace& workspace) {
    World& world = workspace.document.world();
    if (const Entity chosen = workspace.document.entity(workspace.primary()); world.alive(chosen) && world.has<Tiles>(chosen)) return chosen;
    Entity first;
    world.each<const Tiles>([&](Entity entity, const Tiles&) {
        if (first == Entity{} && !world.has<PartContent>(entity)) first = entity;
    });
    return first;
}

void TilesTool::panel(Workspace& workspace, SceneRenderer& renderer, const AssetList& assets) {
    const Entity entity = chosenTiles(workspace);
    if (entity == Entity{}) {
        release();
        ImGui::TextWrapped("Esta cena não tem mapa de blocos.");
        if (ImGui::Button("Criar mapa de blocos...")) workspace.tilesRequest = true;
        return;
    }
    const StringId asset = workspace.document.world().get<Tiles>(entity).asset;
    const TilesPtr map = workspace.game.tiles.find(asset);
    if (!map) {
        release();
        ImGui::TextWrapped("O mapa não tem um arquivo válido. Escolha um em Propriedades ou crie outro.");
        if (ImGui::Button("Criar mapa de blocos...")) workspace.tilesRequest = true;
        return;
    }
    ImGui::TextDisabled("%s, %u x %u", asset.text().c_str(), map->width(), map->height());

    ImGui::SeparatorText("Pincel");
    const auto mode = [&](const char* label, Mode value, const char* tip) {
        if (ImGui::RadioButton(label, mode_ == value)) mode_ = value;
        ImGui::SetItemTooltip("%s", tip);
    };
    mode("Nenhum: o clique escolhe objetos", Mode::None, "Esc");
    mode("Pintar", Mode::Paint, "Põe os blocos escolhidos. Segure Shift para apagar; Alt e clique pega o bloco da cena");
    ImGui::SameLine();
    mode("Retângulo", Mode::Fill, "Preenche do clique até onde soltar. Segure Shift para apagar");
    ImGui::SameLine();
    mode("Apagar", Mode::Erase, "Tira os blocos");

    ImGui::SeparatorText("Blocos");
    column_ = std::clamp(column_, 0, static_cast<int>(map->columns()) - 1);
    row_ = std::clamp(row_, 0, static_cast<int>(map->rows()) - 1);
    across_ = std::clamp(across_, 1, static_cast<int>(map->columns()) - column_);
    down_ = std::clamp(down_, 1, static_cast<int>(map->rows()) - row_);
    palette(*map, renderer.texture(StringId(map->image()), true));

    const TileKind kind = map->kindOf(brushAt(*map, 0, 0));
    const auto shown = std::ranges::find(kKinds, kind, &KindLabel::kind);
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Este bloco").x - ImGui::GetStyle().ItemInnerSpacing.x);
    if (ImGui::BeginCombo("Este bloco", shown->label)) {
        for (const KindLabel& option : kKinds)
            if (ImGui::Selectable(option.label, option.kind == kind))
                change(workspace, asset, "Mudar bloco", [this, chosen = option.kind](TileMapData& data) {
                    for (int row = 0; row < down_; ++row)
                        for (int column = 0; column < across_; ++column) data.setKind(brushAt(data, column, row), chosen);
                });
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Vale para todas as casas com ele. Para barrar, o objeto precisa do componente Colisão com a forma tiles");
    sheet(workspace, asset, *map, assets);
}

// A imagem, com os blocos separados por linhas. Arrastar escolhe vários.
void TilesTool::palette(const TileMapData& map, uint32_t texture) {
    const auto columns = static_cast<int>(map.columns()), rows = static_cast<int>(map.rows());
    const float width = std::max(ImGui::GetContentRegionAvail().x, 32.0f);
    const float cell = std::floor(std::clamp(width / static_cast<float>(columns), 8.0f, ImGui::GetFontSize() * 4));
    const ImVec2 size(cell * static_cast<float>(columns), cell * static_cast<float>(rows));
    ImGui::BeginChild("imagem", {0, std::min(size.y, ImGui::GetFontSize() * 24)}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("blocos", size);
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.AddRectFilled(corner, {corner.x + size.x, corner.y + size.y}, IM_COL32(70, 76, 90, 255));
    if (texture) list.AddImage(uiTexture(rhi::TextureHandle{texture}), corner, {corner.x + size.x, corner.y + size.y});

    const ImVec2 mouse = ImGui::GetMousePos();
    const auto under = [&](float at, float from, int count) { return std::clamp(static_cast<int>(std::floor((at - from) / cell)), 0, count - 1); };
    const int x = under(mouse.x, corner.x, columns), y = under(mouse.y, corner.y, rows);
    if (ImGui::IsItemActivated()) picking_ = ImVec2(static_cast<float>(x), static_cast<float>(y));
    if (!ImGui::IsItemActive()) picking_.reset();
    if (picking_) {
        const int fromX = static_cast<int>(picking_->x), fromY = static_cast<int>(picking_->y);
        column_ = std::min(x, fromX);
        row_ = std::min(y, fromY);
        across_ = std::abs(x - fromX) + 1;
        down_ = std::abs(y - fromY) + 1;
        if (mode_ == Mode::None || mode_ == Mode::Erase) mode_ = Mode::Paint;
    }
    for (int i = 1; i < columns; ++i) {
        const float at = corner.x + cell * static_cast<float>(i);
        list.AddLine({at, corner.y}, {at, corner.y + size.y}, IM_COL32(0, 0, 0, 70));
    }
    for (int i = 1; i < rows; ++i) {
        const float at = corner.y + cell * static_cast<float>(i);
        list.AddLine({corner.x, at}, {corner.x + size.x, at}, IM_COL32(0, 0, 0, 70));
    }
    for (int tile = 0; tile < columns * rows; ++tile) {
        const char* mark = std::ranges::find(kKinds, map.kindOf(static_cast<uint16_t>(tile + 1)), &KindLabel::kind)->mark;
        if (!mark) continue;
        const ImVec2 at(corner.x + cell * static_cast<float>(tile % columns) + 3, corner.y + cell * static_cast<float>(tile / columns) + 1);
        list.AddText({at.x + 1, at.y + 1}, IM_COL32(0, 0, 0, 220), mark);
        list.AddText(at, IM_COL32(255, 255, 255, 255), mark);
    }
    const ImVec2 low(corner.x + cell * static_cast<float>(column_), corner.y + cell * static_cast<float>(row_));
    list.AddRect(low, {low.x + cell * static_cast<float>(across_), low.y + cell * static_cast<float>(down_)}, kChosenColor, 0.0f, 2.0f);
    ImGui::EndChild();
}

void TilesTool::sheet(Workspace& workspace, StringId asset, const TileMapData& map, const AssetList& assets) {
    if (!ImGui::CollapsingHeader("Imagem e tamanho do mapa")) return;
    const float width = -ImGui::GetFontSize() * 6;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("Imagem", map.image().c_str())) {
        for (const std::string& file : assets.inFolder("assets", ".png"))
            if (ImGui::Selectable(file.c_str(), file == map.image()))
                change(workspace, asset, "Trocar imagem dos blocos", [file](TileMapData& data) { data.setImage(file, data.columns(), data.rows()); });
        ImGui::EndCombo();
    }
    std::array<int, 2> parts{static_cast<int>(map.columns()), static_cast<int>(map.rows())};
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputInt2("Divisões", parts.data(), ImGuiInputTextFlags_EnterReturnsTrue) && parts[0] > 0 && parts[1] > 0)
        change(workspace, asset, "Dividir imagem dos blocos", [parts](TileMapData& data) {
            data.setImage(data.image(), static_cast<uint32_t>(parts[0]), static_cast<uint32_t>(parts[1]));
        });
    ImGui::SetItemTooltip("Quantas colunas e quantas fileiras de blocos há na imagem; Enter aplica");

    if (sizeOf_ != map.revision()) {
        sizeOf_ = map.revision();
        width_ = static_cast<int>(map.width());
        height_ = static_cast<int>(map.height());
    }
    std::array<int, 2> size{width_, height_};
    ImGui::SetNextItemWidth(width);
    if (ImGui::InputInt2("Tamanho", size.data())) {
        width_ = std::clamp(size[0], 1, static_cast<int>(TileMapData::kMaxSide));
        height_ = std::clamp(size[1], 1, static_cast<int>(TileMapData::kMaxSide));
    }
    ImGui::SetItemTooltip("Do mapa, em casas. Cresce para a direita e para cima");
    ImGui::BeginDisabled(width_ == static_cast<int>(map.width()) && height_ == static_cast<int>(map.height()));
    if (ImGui::Button("Mudar tamanho"))
        change(workspace, asset, "Mudar tamanho do mapa", [wide = width_, high = height_](TileMapData& data) {
            data.resize(static_cast<uint32_t>(wide), static_cast<uint32_t>(high));
        });
    ImGui::EndDisabled();
}

void TilesTool::reset() {
    release();
    stroke_.reset();
    picking_.reset();
    sizeOf_ = 0;
}

uint16_t TilesTool::brushAt(const TileMapData& map, int column, int row) const {
    const auto wrap = [](int value, int size) { return (value % size + size) % size; };
    const int x = column_ + wrap(column, across_), y = row_ + wrap(row, down_);
    return static_cast<uint16_t>(static_cast<uint32_t>(y) * map.columns() + static_cast<uint32_t>(x) + 1);
}

void TilesTool::put(Cell cell, uint16_t tile) {
    TileMapData& data = *stroke_->data;
    const uint16_t before = data.tile(cell.x, cell.y);
    if (before == tile || !data.contains(cell.x, cell.y)) return;
    data.setTile(cell.x, cell.y, tile);
    stroke_->changes.push_back({cell, before, tile});
}

// O pedaço escolhido, com o canto de cima, à esquerda, em at.
void TilesTool::stamp(Cell at) {
    if (stroke_->mode == Mode::Erase) return put(at, 0);
    for (int row = 0; row < down_; ++row)
        for (int column = 0; column < across_; ++column) put({at.x + column, at.y - row}, brushAt(*stroke_->data, column, row));
}

void TilesTool::finish(Workspace& workspace) {
    if (!stroke_) return;
    const Stroke done = std::move(*stroke_);
    stroke_.reset();
    if (done.changes.empty()) return;
    workspace.later([&workspace, data = done.data, changes = std::make_shared<const std::vector<Change>>(done.changes),
                     label = done.mode == Mode::Erase ? "Apagar blocos" : "Pintar blocos"] {
        workspace.document.record(label, [data, changes](bool forward) {
            if (forward)
                for (const Change& one : *changes) data->setTile(one.cell.x, one.cell.y, one.after);
            else // a mesma casa pode ter mudado duas vezes
                for (size_t i = changes->size(); i-- > 0;) data->setTile((*changes)[i].cell.x, (*changes)[i].cell.y, (*changes)[i].before);
        });
    });
}

void TilesTool::use(Workspace& workspace, const Projection& view, ImDrawList& list, bool hovered) {
    World& world = workspace.document.world();
    const Entity entity = active() ? chosenTiles(workspace) : Entity{};
    const TilesPtr map = entity == Entity{} ? nullptr : workspace.game.tiles.find(world.get<Tiles>(entity).asset);
    if (!map) return finish(workspace);

    const Tiles& tiles = world.get<Tiles>(entity);
    Transform place = worldTransform(world, entity);
    place.scale = place.scale * tiles.size; // agora, em casas
    const auto corner = [&](int x, int y) {
        return place.position + rotate(place.rotation, {static_cast<float>(x) * place.scale.x, static_cast<float>(y) * place.scale.y, 0});
    };
    const auto outline = [&](Cell low, Cell high, ImU32 color) { // high: a primeira casa de fora
        const std::array points{corner(low.x, low.y), corner(high.x, low.y), corner(high.x, high.y), corner(low.x, high.y)};
        for (size_t i = 0; i < points.size(); ++i) drawLine(list, view, points[i], points[(i + 1) % points.size()], color, 2);
    };
    outline({0, 0}, {static_cast<int>(map->width()), static_cast<int>(map->height())}, IM_COL32(255, 255, 255, 110));

    const ImGuiIO& io = ImGui::GetIO();
    const Mode mode = stroke_ ? stroke_->mode : io.KeyShift ? Mode::Erase : mode_;
    const bool filling = mode_ == Mode::Fill;
    const Ray ray = view.toRay(ImGui::GetMousePos());
    const auto point = hitPlane(ray, place.position, rotate(place.rotation, {0, 0, 1}));
    if (point && (hovered || stroke_)) {
        const TileSpot spot = cellAt(world, entity, *map, *point);
        const Cell at{spot.x, spot.y};
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (io.KeyAlt) { // conta-gotas
                if (spot.tile != 0) {
                    column_ = static_cast<int>((spot.tile - 1u) % map->columns());
                    row_ = static_cast<int>((spot.tile - 1u) / map->columns());
                    across_ = down_ = 1;
                }
            } else {
                stroke_ = {workspace.editTiles(tiles.asset), mode, at, at, {}};
                if (!filling) stamp(at);
            }
        }
        if (stroke_ && !filling && !(at == stroke_->last)) { // sem pular casas quando o mouse vai depressa
            const Cell from = stroke_->last;
            const int steps = std::min(std::max(std::abs(at.x - from.x), std::abs(at.y - from.y)), 4096);
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const auto between = [&](int a, int b) { return a + static_cast<int>(std::lround(static_cast<float>(b - a) * t)); };
                const Cell next{between(from.x, at.x), between(from.y, at.y)};
                // O pedaço inteiro anda de tamanho em tamanho, para o desenho dele continuar.
                if (mode == Mode::Erase || ((next.x - stroke_->first.x) % across_ == 0 && (next.y - stroke_->first.y) % down_ == 0)) stamp(next);
            }
        }
        if (stroke_) stroke_->last = at;

        const Cell first = stroke_ ? stroke_->first : at;
        const ImU32 color = mode == Mode::Erase ? IM_COL32(255, 110, 90, 255) : kChosenColor;
        if (filling) outline({std::min(first.x, at.x), std::min(first.y, at.y)}, {std::max(first.x, at.x) + 1, std::max(first.y, at.y) + 1}, color);
        else if (mode == Mode::Erase) outline(at, {at.x + 1, at.y + 1}, color);
        else outline({at.x, at.y - down_ + 1}, {at.x + across_, at.y + 1}, color);
    }
    if (!stroke_ || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    if (filling) {
        const int left = std::max(std::min(stroke_->first.x, stroke_->last.x), 0), top = std::min(std::max(stroke_->first.y, stroke_->last.y), static_cast<int>(map->height()) - 1);
        const int right = std::min(std::max(stroke_->first.x, stroke_->last.x), static_cast<int>(map->width()) - 1), bottom = std::max(std::min(stroke_->first.y, stroke_->last.y), 0);
        for (int y = top; y >= bottom; --y)
            for (int x = left; x <= right; ++x) put({x, y}, mode == Mode::Erase ? uint16_t{0} : brushAt(*stroke_->data, x - left, top - y));
    }
    finish(workspace);
}

} // namespace eng
