#include "terrain_tool.h"

#include "part_preview.h"

#include <engine/scene_terrain/components.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <utility>

namespace eng {
namespace {

constexpr float kReach = 5000; // até onde o mouse alcança o chão
constexpr float kStep = 1.0f / 60;
constexpr int kMaxSteps = 6; // por quadro, para um quadro lento não atrasar os seguintes

struct BrushTool {
    BrushKind kind;
    const char* label;
    const char* tip;
    const char* edit; // no histórico
};
constexpr BrushTool kTools[] = {
    {BrushKind::Raise, "Erguer", "Segure Shift para cavar", "Erguer terreno"},
    {BrushKind::Flatten, "Nivelar", "Leva tudo para a altura de onde o clique começou", "Nivelar terreno"},
    {BrushKind::Smooth, "Alisar", "Tira pontas e degraus", "Alisar terreno"},
    {BrushKind::Roughen, "Ondular", "Pequenas irregularidades", "Ondular terreno"},
    {BrushKind::Ground, "Pintar chão", "As cores e texturas ficam em Propriedades, no componente Terreno", "Pintar chão"},
    {BrushKind::Plant, "Plantar", "Segure Shift para tirar", "Plantar"},
};

const BrushTool& toolOf(BrushKind kind) { return *std::ranges::find(kTools, kind, &BrushTool::kind); }

void drawCircle(ImDrawList& list, const Projection& view, const TerrainData& data, Vec3 origin, Vec3 at, float radius, ImU32 color) {
    constexpr int kPoints = 64;
    Vec3 previous;
    for (int i = 0; i <= kPoints; ++i) {
        const float angle = static_cast<float>(i) / kPoints * 2 * std::numbers::pi_v<float>;
        Vec3 point{at.x + std::cos(angle) * radius, 0, at.z + std::sin(angle) * radius};
        point.y = data.heightAt(point.x, point.z) + 0.05f;
        if (i > 0) drawLine(list, view, origin + previous, origin + point, color, 2);
        previous = point;
    }
}

// O que nasce em cada planta pintada deste terreno.
std::array<std::string, TerrainData::kChannels> plantNames(Workspace& workspace, Entity terrain) {
    std::array<std::string, TerrainData::kChannels> names;
    World& world = workspace.document.world();
    const auto add = [&](Entity entity, uint32_t channel, const char* what) {
        if (channel < 1 || channel > names.size() || terrainOf(world, entity) != terrain) return;
        std::string& name = names[channel - 1];
        if (!name.empty()) name += ", ";
        name += entity == terrain ? what : workspace.document.name(workspace.document.object(entity));
    };
    world.each<const Grass>([&](Entity entity, const Grass& grass) { add(entity, grass.channel, "Capim"); });
    world.each<const Plants>([&](Entity entity, const Plants& plants) { add(entity, plants.channel, "Plantas"); });
    return names;
}

} // namespace

Entity chosenTerrain(Workspace& workspace) {
    World& world = workspace.document.world();
    if (const Entity chosen = workspace.document.entity(workspace.primary()); world.alive(chosen))
        if (const Entity terrain = terrainOf(world, chosen); terrain != Entity{}) return terrain;
    Entity first;
    world.each<const Terrain>([&](Entity entity, const Terrain&) {
        if (first == Entity{} && !world.has<PartContent>(entity)) first = entity;
    });
    return first;
}

void TerrainTool::panel(Workspace& workspace) {
    const Entity entity = chosenTerrain(workspace);
    if (entity == Entity{}) {
        active_ = false;
        ImGui::TextWrapped("Esta cena não tem terreno.");
        if (ImGui::Button("Criar terreno...")) workspace.terrainRequest = true;
        return;
    }
    const Terrain& look = workspace.document.world().get<Terrain>(entity);
    const TerrainPtr data = workspace.game.terrains.find(look.asset);
    if (!data) {
        active_ = false;
        ImGui::TextWrapped("O terreno não tem um arquivo válido. Escolha um em Propriedades ou crie outro.");
        if (ImGui::Button("Criar terreno...")) workspace.terrainRequest = true;
        return;
    }
    ImGui::TextDisabled("%s, %.0f x %.0f", look.asset.text().c_str(), data->width(), data->width());

    ImGui::SeparatorText("Pincel");
    if (ImGui::RadioButton("Nenhum: o clique escolhe objetos", !active_)) active_ = false;
    if (ImGui::BeginTable("pincéis", 2)) {
        for (const BrushTool& tool : kTools) {
            ImGui::TableNextColumn();
            if (ImGui::RadioButton(tool.label, active_ && brush_.kind == tool.kind)) {
                brush_.kind = tool.kind;
                active_ = true;
            }
            ImGui::SetItemTooltip("%s", tool.tip);
        }
        ImGui::EndTable();
    }
    const float width = -ImGui::GetFontSize() * 5;
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("Raio", &brush_.radius, 0.5f, 100, "%.1f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    float percent = brush_.strength * 100;
    ImGui::SetNextItemWidth(width);
    if (ImGui::SliderFloat("Força", &percent, 1, 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) brush_.strength = percent / 100;
    if (!active_) return;
    ImGui::TextWrapped("%s", toolOf(brush_.kind).tip);

    if (brush_.kind == BrushKind::Ground) {
        ImGui::SeparatorText("Chão");
        const std::array layers{std::pair{look.color1, look.texture1}, std::pair{look.color2, look.texture2},
                                std::pair{look.color3, look.texture3}, std::pair{look.color4, look.texture4}};
        for (uint32_t i = 0; i < layers.size(); ++i) {
            const auto& [color, texture] = layers[i];
            ImGui::PushID(static_cast<int>(i));
            const ImVec4 shown{static_cast<float>(color.r) / 255, static_cast<float>(color.g) / 255, static_cast<float>(color.b) / 255, 1};
            if (ImGui::ColorButton("cor", shown, ImGuiColorEditFlags_NoTooltip)) ground_ = i;
            ImGui::SameLine();
            const std::string label = std::format("{}  {}{}", i + 1, texture.empty() ? "só cor" : texture.text(),
                                                  look.cliff == i + 1 ? " (encostas)" : "");
            if (ImGui::RadioButton(label.c_str(), ground_ == i)) ground_ = i;
            ImGui::PopID();
        }
    } else if (brush_.kind == BrushKind::Plant) {
        ImGui::SeparatorText("Planta");
        const auto names = plantNames(workspace, entity);
        for (uint32_t i = 0; i < names.size(); ++i)
            if (ImGui::RadioButton(std::format("{}  {}", i + 1, names[i].empty() ? "(nada nasce aqui)" : names[i]).c_str(), plant_ == i)) plant_ = i;
        ImGui::TextWrapped("Para escolher o que nasce em cada uma: menu Criar, Terreno, Capim ou Plantas.");
    }
}

void TerrainTool::reset() {
    active_ = false;
    stroke_.reset();
    before_.reset();
    beforeOf_.reset();
}

void TerrainTool::begin(std::shared_ptr<TerrainData> data, Vec3 at) {
    const std::optional<GridRect> changed = before_ && beforeOf_ == data ? data->changedSince(before_->revision()) : std::nullopt;
    if (!changed || !changed->empty()) before_ = *data;
    beforeOf_ = data;
    Brush brush = brush_;
    brush.level = at.y;
    brush.channel = brush.kind == BrushKind::Ground ? ground_ : plant_;
    stroke_ = {std::move(data), toolOf(brush.kind).edit, brush, at, {}, 0};
}

void TerrainTool::finish(Workspace& workspace) {
    if (!stroke_) return;
    const Stroke done = std::move(*stroke_);
    stroke_.reset();
    if (done.area.empty()) return;
    const auto before = std::make_shared<const TerrainPiece>(copyPiece(*before_, done.area));
    const auto after = std::make_shared<const TerrainPiece>(copyPiece(*done.data, done.area));
    workspace.later([&workspace, label = done.label, data = done.data, before, after] {
        workspace.document.record(label, [data, before, after](bool forward) { pastePiece(*data, forward ? *after : *before); });
    });
}

void TerrainTool::use(Workspace& workspace, const Projection& view, ImDrawList& list, bool hovered, float seconds) {
    World& world = workspace.document.world();
    const Entity entity = active_ ? chosenTerrain(workspace) : Entity{};
    const TerrainPtr shown = entity == Entity{} ? nullptr : workspace.game.terrains.find(world.get<Terrain>(entity).asset);
    if (!shown || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) finish(workspace);
    if (!shown || (!hovered && !stroke_)) return;

    const Vec3 origin = terrainOrigin(world, entity);
    const Ray ray = view.toRay(ImGui::GetMousePos());
    const std::optional<float> hit = shown->raycast(ray.origin - origin, ray.direction * kReach);
    if (!hit) return;
    const Vec3 at = ray.origin - origin + ray.direction * (kReach * *hit);
    const bool reverse = ImGui::GetIO().KeyShift && (brush_.kind == BrushKind::Raise || brush_.kind == BrushKind::Plant);
    drawCircle(list, view, *shown, origin, at, brush_.radius, reverse ? IM_COL32(255, 110, 90, 255) : IM_COL32(255, 255, 255, 230));
    drawCircle(list, view, *shown, origin, at, brush_.radius * 0.5f, IM_COL32(255, 255, 255, 90));

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) begin(workspace.editTerrain(world.get<Terrain>(entity).asset), at);
    if (!stroke_) return;
    stroke_->brush.reverse = reverse;
    stroke_->time = std::min(stroke_->time + seconds, kStep * kMaxSteps);
    const int steps = static_cast<int>(stroke_->time / kStep);
    if (steps == 0) return;
    stroke_->time -= static_cast<float>(steps) * kStep;
    for (int i = 1; i <= steps; ++i) { // acompanha o mouse em vez de pular
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const GridRect touched = paint(*stroke_->data, stroke_->brush, std::lerp(stroke_->last.x, at.x, t), std::lerp(stroke_->last.z, at.z, t), kStep);
        stroke_->area = join(stroke_->area, touched);
    }
    stroke_->last = at;
}

} // namespace eng
