#include "workspace.h"

#include <engine/core/file.h>
#include <engine/platform/image.h>
#include <engine/core/log.h>
#include <engine/terrain/file.h>
#include <engine/terrain/generate.h>
#include <engine/tiles/file.h>

#include <algorithm>
#include <array>
#include <exception>
#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr std::string_view kScenes = "scenes/";

constexpr const char* kNewScene = R"({"version": 1, "settings": {}, "entities": [
  {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [60, 1, 60]}, "Name": {"value": "Chão"},
                  "Model": {"color": "#6E8F5A"}, "Body": {}}},
  {"components": {"Transform": {"position": [0, 1.02, 0]}, "Name": {"value": "Partida"}, "Spawn": {}}}
]})";

void writeTerrainFile(const std::filesystem::path& file, const TerrainData& terrain) {
    const std::vector<std::byte> bytes = writeTerrain(terrain);
    writeTextFile(file, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

// Um arquivo novo, direto na pasta.
std::filesystem::path newFile(const std::filesystem::path& folder, const std::string& name, std::string_view extension = ".json") {
    if (name.size() <= extension.size() || name.find_first_of("/<>\"|?*") != std::string::npos)
        throw std::runtime_error(std::format("nome inválido: {}", name));
    const std::filesystem::path file = resolveInside(folder, name);
    if (std::filesystem::exists(file)) throw std::runtime_error(std::format("{} já existe", toUtf8(file)));
    std::filesystem::create_directories(folder);
    return file;
}

} // namespace

Workspace::Workspace(const std::filesystem::path& root, const std::string& opened)
    : game(loadGame(root)), file(opened.empty() ? std::string(kScenes) + game.scene : opened),
      document(createGameRegistry(), readTextFile(resolveInside(root, file)), game.objects), fileText_(readTextFile(path())) {}

ObjectId Workspace::insertParent() const {
    const auto& roots = document.children(kSceneRoot);
    return editingObject() && !roots.empty() && document.original(roots.front()).empty() ? roots.front() : kSceneRoot;
}

Game Workspace::playable(const std::string& scene) const {
    Game result = loadGame(game.root); // relê game.json e input.json
    if (editingObject()) {
        result.objects.set(file.substr(file.find('/') + 1), document.save());
        if (result.scenes.contains(scene)) result.scene = scene;
    } else {
        result.scene = file.substr(kScenes.size());
        result.scenes[result.scene] = document.save();
    }
    for (const auto& [name, terrain] : terrains_)
        if (terrain.data->revision() != terrain.saved) result.terrains.set(name, terrain.data);
    for (const auto& [name, tiles] : tiles_)
        if (tiles.data->revision() != tiles.saved) result.tiles.set(name, tiles.data);
    return result;
}

std::shared_ptr<TerrainData> Workspace::editTerrain(StringId asset) {
    const std::string& name = asset.text();
    if (const auto open = terrains_.find(name); open != terrains_.end()) return open->second.data;
    const TerrainPtr original = game.terrains.find(name);
    if (!original) throw std::runtime_error(std::format("o terreno {} não existe", name));
    auto data = std::make_shared<TerrainData>(*original);
    terrains_[name] = {data, data->revision()};
    game.terrains.set(name, data);
    return data;
}

void Workspace::createTerrain(const NewTerrain& options) {
    const std::string name = options.name + kTerrainExtension;
    const std::filesystem::path target = newFile(game.root / "assets" / "terrains", name, kTerrainExtension);
    auto data = std::make_shared<TerrainData>(options.side, options.cell);
    const float width = data->width();
    if (options.hills) raiseHills(*data, {.height = options.height, .size = width / 4, .clearing = width / 12, .seed = options.seed});
    writeTerrainFile(target, *data);
    const std::string asset = "terrains/" + name;
    game.terrains.set(asset, std::move(data));

    Json object = Json::parse(R"({"components": {"Transform": {}, "Name": {"value": "Terreno"}, "Terrain": {}, "Grass": {},
        "Body": {"shape": "terrain", "friction": 0.9}}})");
    Json components = *object.find("components");
    Json terrain = Json::object();
    terrain.set("asset", asset);
    components.set("Terrain", std::move(terrain));
    object.set("components", std::move(components));
    select({document.create(insertParent(), object)});
    log::info("Terreno criado em {}", toUtf8(target));
}

std::shared_ptr<TileMapData> Workspace::editTiles(StringId asset) {
    const std::string& name = asset.text();
    if (const auto open = tiles_.find(name); open != tiles_.end()) return open->second.data;
    const TilesPtr original = game.tiles.find(name);
    if (!original) throw std::runtime_error(std::format("o mapa de blocos {} não existe", name));
    auto data = std::make_shared<TileMapData>(*original);
    tiles_[name] = {data, data->revision()};
    game.tiles.set(name, data);
    return data;
}

void Workspace::createTiles(const NewTiles& options) {
    if (options.image.empty()) throw std::runtime_error("escolha a imagem dos blocos");
    const Extent2D size = decodePng(readFile(resolveInside(game.root / "assets", options.image))).size;
    const uint32_t side = std::max(options.tileSize, 1u);
    if (size.width < side || size.height < side)
        throw std::runtime_error(std::format("a imagem tem {} x {} pontos, menos que um bloco", size.width, size.height));
    auto data = std::make_shared<TileMapData>(options.width, options.height, options.image, size.width / side, size.height / side);
    const std::string name = options.name + kTilesExtension;
    const std::filesystem::path target = newFile(game.root / "assets" / "tiles", name, kTilesExtension);
    writeTextFile(target, writeTiles(*data));
    const std::string asset = "tiles/" + name;
    game.tiles.set(asset, std::move(data));

    Json tiles = Json::object();
    tiles.set("asset", asset);
    Json components = Json::parse(R"({"Transform": {}, "Name": {"value": "Mapa de blocos"}, "Body": {"shape": "tiles"}})");
    components.set("Tiles", std::move(tiles));
    Json object = Json::object();
    object.set("components", std::move(components));
    select({document.create(insertParent(), object)});
    log::info("Mapa de blocos criado em {}", toUtf8(target));
}

bool Workspace::selected(ObjectId object) const { return std::ranges::find(selection_, object) != selection_.end(); }

void Workspace::toggle(ObjectId object) {
    if (std::erase(selection_, object) == 0) selection_.push_back(object);
}

void Workspace::runPending() {
    for (const auto& change : std::exchange(pending_, {})) {
        try {
            change();
        } catch (const std::exception& error) {
            log::error("{}", error.what());
        }
    }
    std::erase_if(selection_, [&](ObjectId object) { return object == kSceneRoot || !document.exists(object); });
}

void Workspace::makeReusable(ObjectId object, const std::string& name) {
    const std::filesystem::path target = newFile(game.root / "objects", name);
    const std::string text = document.originalText(object);
    document.link(object, name, text);
    try {
        writeTextFile(target, text);
    } catch (...) {
        document.undo();
        throw;
    }
    log::info("Objeto reutilizável criado em {}", toUtf8(target));
}

bool Workspace::changedOutside() const {
    try {
        return readTextFile(path()) != fileText_;
    } catch (const std::runtime_error&) {
        return false; // apagado: salvar cria de novo
    }
}

void Workspace::save() {
    std::string text = document.save();
    if (editingObject()) { // recusa um original com duas raízes ou que contém ele mesmo
        ObjectLibrary objects = document.objects();
        objects.set(file.substr(file.find('/') + 1), text);
    }
    for (auto& [name, terrain] : terrains_) {
        if (terrain.data->revision() == terrain.saved) continue;
        writeTerrainFile(game.root / "assets" / fromUtf8(name), *terrain.data);
        terrain.saved = terrain.data->revision();
    }
    for (auto& [name, tiles] : tiles_) {
        if (tiles.data->revision() == tiles.saved) continue;
        writeTextFile(game.root / "assets" / fromUtf8(name), writeTiles(*tiles.data));
        tiles.saved = tiles.data->revision();
    }
    writeTextFile(path(), text);
    fileText_ = std::move(text);
    document.markSaved();
    log::info("Salvo em {}", toUtf8(path()));
}

std::string suggestedFileName(std::string_view name) {
    // As letras com acento do português têm dois bytes em UTF-8: 0xC3 e um destes.
    constexpr std::string_view kPlain = "aaaaaaaceeeeiiiidnooooo-ouuuuyty";
    std::string result;
    for (size_t i = 0; i < name.size(); ++i) {
        auto c = static_cast<unsigned char>(name[i]);
        if (c == 0xC3 && i + 1 < name.size()) c = static_cast<unsigned char>(kPlain[static_cast<unsigned char>(name[++i]) & 0x1F]);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) result += static_cast<char>(c);
        else if (!result.empty() && result.back() != '-') result += '-';
    }
    while (!result.empty() && result.back() == '-') result.pop_back();
    return result.empty() ? "objeto" : result;
}

void createScene(const std::filesystem::path& root, const std::string& name) {
    writeTextFile(newFile(root / "scenes", name), Json::parse(kNewScene).dump());
}

} // namespace eng
