#include "actions.h"

#include "asset_list.h"
#include "terrain_tool.h"

#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>
#include <engine/streaming/parts.h>

#include <imgui.h>

#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace eng {
namespace {

// components: objeto JSON com os componentes; a posição é acrescentada. original: nome, se for uma cópia. children: o
// que vem dentro, como no arquivo de cena.
void create(Workspace& workspace, ObjectId parent, Vec3 position, Json components, bool networked = false,
            const std::string& original = {}, Json children = {}) {
    if (parent == kSceneRoot) parent = workspace.insertParent();
    workspace.later([&workspace, parent, position, components = std::move(components), networked, original,
                     children = std::move(children)]() mutable {
        SceneDocument& scene = workspace.document;
        Transform place{.position = {std::round(position.x * 100) / 100, std::round(position.y * 100) / 100,
                                     std::round(position.z * 100) / 100}};
        if (parent != kSceneRoot) place.position = relativeTo(worldTransform(scene.world(), scene.entity(parent)), place).position;
        const Json* given = components.find("Transform");
        Json transform = given ? *given : Json::object();
        transform.set("position", fields::toJson(place.position));
        components.set("Transform", std::move(transform));
        Json object = Json::object();
        if (!original.empty()) object.set("object", original);
        if (networked) object.set("networked", true);
        object.set("components", std::move(components));
        if (children.isArray()) object.set("children", std::move(children));
        workspace.select({scene.create(parent, object)});
    });
}

void setComponentField(Workspace& workspace, ObjectId target, const char* component, const char* field,
                       const std::string& value) {
    workspace.later([&workspace, target, component, field, value] {
        SceneDocument& scene = workspace.document;
        const ComponentType& type = *scene.registry().find(component);
        const Entity entity = scene.entity(target);
        Json changed = type.has(scene.world(), entity) ? type.saveJson(scene.world(), entity) : Json::object();
        changed.set(field, value);
        scene.setComponent(std::array{target}, type, changed);
        workspace.select({target});
    });
}

Json partOf(const std::string& scene) {
    Json part = Json::object();
    part.set("scene", scene);
    Json components = Json::object();
    components.set("Part", std::move(part));
    return components;
}

// Um carro de blocos, para trocar os modelos.
constexpr const char* kCar = R"({"Name": {"value": "Carro"}, "Vehicle": {},
    "Body": {"motion": "dynamic", "mass": 1200, "size": [1.8, 0.8, 4]}})";
constexpr const char* kCarParts = R"([
    {"components": {"Name": {"value": "Carroceria"}, "Transform": {"scale": [1.8, 0.8, 4]}, "Model": {"color": "#C03A2B"}}},
    {"components": {"Name": {"value": "Banco do motorista"}, "Transform": {"position": [-0.4, 0.9, 0]}, "Seat": {"driver": true}}},
    {"components": {"Name": {"value": "Banco"}, "Transform": {"position": [0.4, 0.9, 0]}, "Seat": {"exit": [2, 0, 0]}}},
    {"components": {"Name": {"value": "Roda"}, "Transform": {"position": [-0.9, -0.35, -1.3], "scale": [0.25, 0.56, 0.56]}, "Model": {"color": "#202020"}, "Wheel": {"steer": 32}}},
    {"components": {"Name": {"value": "Roda"}, "Transform": {"position": [0.9, -0.35, -1.3], "scale": [0.25, 0.56, 0.56]}, "Model": {"color": "#202020"}, "Wheel": {"steer": 32}}},
    {"components": {"Name": {"value": "Roda"}, "Transform": {"position": [-0.9, -0.35, 1.3], "scale": [0.25, 0.56, 0.56]}, "Model": {"color": "#202020"}, "Wheel": {"drive": true}}},
    {"components": {"Name": {"value": "Roda"}, "Transform": {"position": [0.9, -0.35, 1.3], "scale": [0.25, 0.56, 0.56]}, "Model": {"color": "#202020"}, "Wheel": {"drive": true}}}
    ])";

} // namespace

void createMenu(Workspace& workspace, ObjectId parent, Vec3 position) {
    const auto item = [&](const char* label, const char* components, bool networked = false, const char* children = nullptr) {
        if (ImGui::MenuItem(label))
            create(workspace, parent, position, Json::parse(components), networked, {}, children ? Json::parse(children) : Json{});
    };
    item("Bloco", R"({"Model": {}, "Body": {}})");
    item("Bloco que cai", R"({"Model": {}, "Body": {"motion": "dynamic"}})", true);
    item("Grupo vazio", R"({"Name": {"value": "Grupo"}})");
    ImGui::Separator();
    item("Ponto de partida dos jogadores", R"({"Name": {"value": "Partida"}, "Spawn": {}})");
    item("Lâmpada", R"({"Name": {"value": "Lâmpada"}, "Light": {}})");
    if (ImGui::BeginMenu("Partículas")) {
        item("Fogo", R"({"Name": {"value": "Fogo"}, "Particles": {"rate": 60, "life": 0.9, "speed": 1.6, "spread": 25,
            "area": [0.4, 0, 0.4], "size": 0.55, "endSize": 0.1, "color": "#FFB040", "endColor": "#FF3000", "opacity": 0.6, "glow": 3}})");
        item("Fumaça", R"({"Name": {"value": "Fumaça"}, "Particles": {"rate": 12, "life": 4, "speed": 1.2, "spread": 20,
            "drag": 0.3, "size": 0.5, "endSize": 2.2, "color": "#707070", "endColor": "#B0B0B0", "opacity": 0.45}})");
        item("Faíscas", R"({"Name": {"value": "Faíscas"}, "Particles": {"rate": 40, "life": 0.8, "speed": 5, "spread": 70,
            "gravity": 9.8, "size": 0.05, "endSize": 0.02, "color": "#FFE0A0", "endColor": "#FF6010", "glow": 6, "stretch": 0.03}})");
        item("Chuva", R"({"Name": {"value": "Chuva"}, "Particles": {"rate": 1500, "life": 1.2, "speed": -14,
            "spread": 2, "area": [20, 0, 20], "size": 0.03, "endSize": 0.03, "color": "#C0D0E0", "endColor": "#C0D0E0", "opacity": 0.6,
            "endOpacity": 0.6, "stretch": 0.03}})");
        ImGui::EndMenu();
    }
    if (const auto originals = workspace.document.objects().names();
        !originals.empty() && ImGui::BeginMenu("Objeto reutilizável")) {
        for (const std::string& name : originals)
            if (ImGui::MenuItem(name.c_str())) create(workspace, parent, position, Json::object(), false, name);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("2D")) {
        item("Imagem", R"({"Name": {"value": "Imagem"}, "Sprite": {}})");
        ImGui::SetItemTooltip("Sem um arquivo escolhido, é um retângulo da cor");
        item("Bloco", R"({"Name": {"value": "Bloco 2D"}, "Sprite": {}, "Body": {}})");
        item("Bloco que cai", R"({"Name": {"value": "Bloco 2D"}, "Sprite": {}, "Body": {"motion": "dynamic", "flat": true}})", true);
        if (ImGui::MenuItem("Mapa de blocos...")) workspace.tilesRequest = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Terreno")) {
        if (ImGui::MenuItem("Relevo...")) workspace.terrainRequest = true;
        // Dentro do terreno, no centro dele.
        const Entity terrain = chosenTerrain(workspace);
        const auto grow = [&](const char* label, const char* components) {
            if (ImGui::MenuItem(label, nullptr, false, terrain != Entity{}))
                create(workspace, workspace.document.object(terrain), terrainOrigin(workspace.document.world(), terrain), Json::parse(components));
        };
        grow("Capim", R"({"Name": {"value": "Capim"}, "Grass": {}})");
        grow("Plantas", R"({"Name": {"value": "Plantas"}, "Plants": {}, "Body": {"shape": "plants"}})");
        ImGui::SetItemTooltip("Cópias de um modelo, como árvores e pedras, onde a planta for pintada");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Parte do mundo", !workspace.editingObject())) {
        for (const auto& [name, text] : workspace.game.scenes)
            if ("scenes/" + name != workspace.file && ImGui::MenuItem(name.c_str())) create(workspace, parent, position, partOf(name));
        ImGui::EndMenu();
    }
    ImGui::SetItemTooltip("Outra cena, que só existe durante o jogo enquanto há alguém por perto");
    item("Carro", kCar, true, kCarParts);
    item("Assento", R"({"Name": {"value": "Assento"}, "Seat": {}})", true);
    if (ImGui::BeginMenu("Com junta")) {
        item("Porta", R"({"Name": {"value": "Porta"}, "Transform": {"scale": [1.2, 2.2, 0.1]}, "Model": {},
            "Body": {"motion": "dynamic", "mass": 25}, "Joint": {"anchor": [-0.5, 0, 0], "min": -100, "max": 100, "friction": 4}})", true);
        item("Gangorra", R"({"Name": {"value": "Gangorra"}, "Transform": {"scale": [6, 0.15, 1.2]}, "Model": {},
            "Body": {"motion": "dynamic", "mass": 60}, "Joint": {"axis": [0, 0, 1], "min": -18, "max": 18}})", true);
        ImGui::EndMenu();
    }
    item("Som", R"({"Name": {"value": "Som"}, "Sound": {}})");
    item("Área que detecta contato", R"({"Name": {"value": "Área"}, "Body": {"trigger": true, "size": [4, 4, 4]}})");
}

void openPart(Workspace& workspace, ObjectId object) {
    const WorldPart* part = workspace.document.world().find<WorldPart>(workspace.document.entity(object));
    if (part && !part->scene.empty()) workspace.openRequest = "scenes/" + part->scene.text();
}

void reuseMenu(Workspace& workspace, ObjectId object) {
    if (workspace.document.world().has<WorldPart>(workspace.document.entity(object)) && ImGui::MenuItem("Abrir a parte")) openPart(workspace, object);
    const std::string& original = workspace.document.original(object);
    if (original.empty()) {
        if (ImGui::MenuItem("Tornar reutilizável...")) workspace.reuseRequest = object;
        ImGui::SetItemTooltip("Grava este objeto na pasta objects, para usar cópias dele em qualquer cena\ne criar outras pelos scripts");
        return;
    }
    if (ImGui::MenuItem("Abrir o original")) workspace.openRequest = "objects/" + original;
    if (ImGui::MenuItem("Separar do original"))
        workspace.later([&workspace, object] { workspace.document.unlink(std::array{object}); });
    ImGui::SetItemTooltip("Vira um objeto comum: mudanças no original não chegam mais nele");
}

void deleteSelection(Workspace& workspace) {
    workspace.later([&workspace] { workspace.document.erase(workspace.selection()); });
}

void duplicateSelection(Workspace& workspace) {
    workspace.later([&workspace] { workspace.select(workspace.document.duplicate(workspace.selection())); });
}

void useFile(Workspace& workspace, const std::string& file, ObjectId target, Vec3 position, bool flat) {
    const auto inside = [&](std::string_view folder) -> std::optional<std::string> {
        if (!file.starts_with(folder)) return std::nullopt;
        return file.substr(folder.size());
    };
    const std::string extension = extensionOf(file);
    const auto asset = inside("assets/");
    const auto script = inside("scripts/");
    if (const auto original = inside("objects/"); original && extension == ".json") {
        create(workspace, kSceneRoot, position, Json::object(), false, *original);
        return;
    }
    if (const auto scene = inside("scenes/"); scene && extension == ".json" && !workspace.editingObject()) {
        create(workspace, kSceneRoot, position, partOf(*scene));
        return;
    }
    if (asset && extension == ".glb") {
        Json model = Json::object();
        model.set("asset", *asset);
        Json components = Json::object();
        components.set("Model", std::move(model));
        create(workspace, kSceneRoot, position, std::move(components));
        return;
    }
    if (asset && extension == ".terrain") {
        Json terrain = Json::object();
        terrain.set("asset", *asset);
        Json components = Json::parse(R"({"Name": {"value": "Terreno"}, "Grass": {}, "Body": {"shape": "terrain", "friction": 0.9}})");
        components.set("Terrain", std::move(terrain));
        create(workspace, kSceneRoot, {}, std::move(components));
        return;
    }
    if (asset && extension == ".tiles") {
        Json tiles = Json::object();
        tiles.set("asset", *asset);
        Json components = Json::parse(R"({"Name": {"value": "Mapa de blocos"}, "Body": {"shape": "tiles"}})");
        components.set("Tiles", std::move(tiles));
        create(workspace, kSceneRoot, {}, std::move(components));
        return;
    }
    const World& world = workspace.document.world();
    if (asset && extension == ".png" && flat) {
        Json sprite = Json::object();
        sprite.set("image", *asset);
        Json components = Json::object();
        components.set("Sprite", std::move(sprite));
        create(workspace, kSceneRoot, position, std::move(components));
        return;
    }
    const char* component = nullptr;
    const char* field = "asset";
    if (asset && extension == ".png") {
        const bool sprite = target != kSceneRoot && world.has<Sprite>(workspace.document.entity(target));
        component = sprite ? "Sprite" : "Model";
        field = sprite ? "image" : "texture";
    } else if (asset && (extension == ".wav" || extension == ".mp3" || extension == ".flac")) {
        component = "Sound";
    } else if (asset && extension == ".avi") {
        component = "Video";
    } else if (script && extension == ".luau") {
        component = "Script";
    }
    if (!component) log::warn("{}: este tipo de arquivo não vai para a cena", file);
    else if (target == kSceneRoot) log::warn("Solte {} em cima de um objeto", file);
    else setComponentField(workspace, target, component, field, asset ? *asset : *script);
}

} // namespace eng
