#include <engine/scene_renderer/scene_renderer.h>

#include "asset_loader.h"
#include "plant_fields.h"

#include <engine/animation/pose_data.h>
#include <engine/assets/glb.h>
#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <exception>
#include <optional>
#include <utility>

namespace eng {
namespace {

constexpr Color8 kWhite;
constexpr Color8 kMissing{255, 0, 255};
constexpr double kIdle = 60;                    // segundos sem uso até sair da memória
constexpr float kOpening = 0.5f;                // no começo da cena, nada aparece aos poucos
constexpr size_t kUploadPerFrame = 8 * 1024 * 1024; // bytes; ao menos um arquivo

// Multiplicação de luz, que precisa ser feita fora do sRGB.
Color8 multiply(Color8 a, Color8 b) {
    if (a == kWhite) return b;
    if (b == kWhite) return a;
    const auto channel = [](uint8_t x, uint8_t y) { // aproxima sRGB por potência 2.2, que se cancela
        return static_cast<uint8_t>(std::lround(static_cast<float>(x) * static_cast<float>(y) / 255.0f));
    };
    return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a)};
}

Vec3 toLinear(Color8 color) {
    const auto channel = [](uint8_t value) {
        const float srgb = static_cast<float>(value) / 255;
        return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(color.r), channel(color.g), channel(color.b)};
}

float unit(float value) { return std::clamp(value, 0.0f, 1.0f); }

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// "HandL=#600000, Head=#400000"; "*" = todas as partes, e a de depois vale mais. O que estiver mal escrito fica de fora.
void paintBones(const Rig& rig, std::string_view text, std::span<uint32_t> bones) {
    while (!text.empty()) {
        const std::string_view one = text.substr(0, text.find(','));
        text.remove_prefix(std::min(one.size() + 1, text.size()));
        const size_t middle = one.find('=');
        if (middle == std::string_view::npos) continue;
        const std::string_view name = trimmed(one.substr(0, middle)), value = trimmed(one.substr(middle + 1));
        uint32_t rgb = 0;
        if (value.size() != 7 || value[0] != '#' || std::from_chars(value.data() + 1, value.data() + 7, rgb, 16).ptr != value.data() + 7) continue;
        const Color8 color{static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
        const int node = name == "*" ? -1 : rig.findNode(StringId(name));
        for (size_t i = 0; i < bones.size(); ++i)
            if (name == "*" || static_cast<int>(rig.bones[i].node) == node) bones[i] = color.packed();
    }
}

// O mais longe da origem que chega quem está nesta pose. spheres e shapeReach: de LoadedFile.
float reachOf(std::span<const Mat3x4> bones, std::span<const Vec4> spheres, std::span<const float> weights, std::span<const float> shapeReach) {
    float swell = 0, reach = 0;
    for (size_t i = 0; i < weights.size(); ++i) swell += std::abs(weights[i]) * shapeReach[i];
    for (size_t i = 0; i < bones.size(); ++i) {
        const Vec4& sphere = spheres[i];
        if (sphere.w < 0) continue;
        const float size = std::max({length(column(bones[i], 0)), length(column(bones[i], 1)), length(column(bones[i], 2))});
        if (size > 0) reach = std::max(reach, length(transformPoint(bones[i], {sphere.x, sphere.y, sphere.z})) + size * (sphere.w + swell));
    }
    return reach;
}

constexpr Bounds kCubeBounds{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};

} // namespace

SceneRenderer::SceneRenderer(rhi::Device& device, const std::filesystem::path& shaderDir,
                             std::filesystem::path assetDir, const GraphicsOptions& options, TerrainSource terrains, TilesSource tiles)
    : device_(device), renderer_(device, shaderDir, options), assetDir_(std::move(assetDir)), loader_(std::make_unique<AssetLoader>(assetDir_, device.packedTextures())),
      cube_(renderer_.createMesh(makeCube())), animation_([this](StringId asset) { return rig(asset); }), terrains_(std::move(terrains)),
      plants_(std::make_unique<PlantFields>()), tiles_(std::move(tiles)), debris_(debrisSources()) {}

SceneRenderer::~SceneRenderer() {
    for (const auto* textures : {&colorTextures_, &dataTextures_})
        for (const Texture& texture : *textures) device_.destroy(rhi::TextureHandle{texture.id});
    for (const std::unique_ptr<LoadedModel>& loaded : models_)
        if (loaded)
            for (const uint32_t texture : loaded->textures) device_.destroy(rhi::TextureHandle{texture});
}

SceneRenderer::LoadedModel& SceneRenderer::model(StringId asset) {
    static const StringId kCube("cube");
    if (asset.value() >= models_.size()) models_.resize(asset.value() + 1);
    if (models_[asset.value()]) {
        models_[asset.value()]->usedAt = clock_;
        return *models_[asset.value()];
    }
    if (asset == kCube) {
        LoadedModel cube;
        cube.bounds = kCubeBounds;
        cube.parts.push_back({.mesh = cube_, .color = kWhite});
        cube.kept = true;
        keep(asset, std::move(cube));
    } else {
        keep(asset, finish(asset, loader_->now({AssetLoader::Kind::Model, asset})));
    }
    return *models_[asset.value()];
}

SceneRenderer::LoadedModel* SceneRenderer::shown(StringId asset) {
    static const StringId kCube("cube");
    if (!background_ || asset == kCube || (asset.value() < models_.size() && models_[asset.value()])) return &model(asset);
    if (asset.value() >= waiting_.size()) waiting_.resize(asset.value() + 1);
    if (!waiting_[asset.value()]) {
        waiting_[asset.value()] = true;
        ++pending_;
        loader_->request({AssetLoader::Kind::Model, asset});
    }
    ++missing_;
    return nullptr;
}

void SceneRenderer::keep(StringId asset, LoadedModel&& loaded) {
    if (asset.value() < waiting_.size() && waiting_[asset.value()]) {
        waiting_[asset.value()] = false;
        --pending_;
    }
    std::unique_ptr<LoadedModel>& cached = models_[asset.value()];
    cached = std::make_unique<LoadedModel>(std::move(loaded));
    cached->usedAt = clock_;
    if (!cached->rig) return;
    for (const Part& part : cached->parts) {
        if (part.mesh.id >= meshOwners_.size()) meshOwners_.resize(part.mesh.id + 1);
        meshOwners_[part.mesh.id] = cached.get();
    }
}

// Leva para a placa o que a outra linha leu, um pouco por quadro.
void SceneRenderer::finishLoads() {
    size_t sent = 0;
    while (!background_ || sent < kUploadPerFrame) {
        auto ready = loader_->take();
        if (!ready) return;
        auto& [job, file] = *ready;
        sent += std::max<size_t>(file.bytes(), 1);
        if (job.kind != AssetLoader::Kind::Model) {
            keepTexture(job.asset, job.kind == AssetLoader::Kind::Color, file);
        } else {
            if (job.asset.value() >= models_.size()) models_.resize(job.asset.value() + 1);
            keep(job.asset, finish(job.asset, std::move(file)));
        }
    }
}

void SceneRenderer::forgetUnused() {
    if (clock_ - checkedAt_ < 1) return;
    checkedAt_ = clock_;
    for (std::unique_ptr<LoadedModel>& loaded : models_) {
        if (!loaded || loaded->kept || clock_ - loaded->usedAt < kIdle) continue;
        for (const Part& part : loaded->parts) {
            if (part.mesh.id < meshOwners_.size()) meshOwners_[part.mesh.id] = nullptr;
            if (part.mesh.id != cube_.id) renderer_.destroyMesh(part.mesh);
        }
        for (const uint32_t texture : loaded->textures) device_.destroy(rhi::TextureHandle{texture});
        loaded.reset();
    }
    for (std::vector<Texture>* list : {&colorTextures_, &dataTextures_})
        for (Texture& texture : *list) {
            if (texture.state != Texture::State::Ready || clock_ - texture.usedAt < kIdle) continue;
            device_.destroy(rhi::TextureHandle{texture.id});
            texture = {};
        }
}

const Rig* SceneRenderer::rig(StringId asset) {
    const LoadedModel* found = shown(asset);
    return found && found->rig ? &*found->rig : nullptr;
}

uint32_t SceneRenderer::addPose(LoadedModel& model, const World& world, Entity entity, std::string_view paint) const {
    const Rig& rig = *model.rig;
    const std::span<const Mat3x4> nodes = animation_.nodes(entity);
    const size_t count = rig.bones.size(), forms = rig.shapes.size();
    const size_t pose = model.bones.size() / count;
    const bool resting = nodes.size() != rig.nodes.size();
    const ScriptShapes* shapes = forms > 0 ? world.find<ScriptShapes>(entity) : nullptr;
    const ScriptTints* tints = world.find<ScriptTints>(entity);
    const std::vector<uint32_t> colors = tints ? readTints(tints->colors.bytes(), rig.nodes.size()) : std::vector<uint32_t>{};
    if ((resting && paint.empty() && !shapes && colors.empty()) || pose >= kMaxPoses) return 0;
    model.bones.resize((pose + 1) * count);
    const std::span<Mat3x4> bones = std::span(model.bones).subspan(pose * count);
    if (resting) std::copy_n(model.bones.begin(), count, bones.begin());
    else placeBones(rig, nodes, bones);
    // As listas de cores e de alcance só existem se alguém as usa.
    if (!paint.empty() || !model.paints.empty()) model.paints.resize(model.bones.size());
    if (!paint.empty()) paintBones(rig, paint, std::span(model.paints).subspan(pose * count));
    if (!colors.empty() || !model.tints.empty()) model.tints.resize(model.bones.size(), kWhite.packed());
    if (!colors.empty())
        for (size_t i = 0; i < count; ++i) {
            const uint32_t color = colors[rig.bones[i].node];
            model.tints[pose * count + i] = Color8{static_cast<uint8_t>(color >> 16), static_cast<uint8_t>(color >> 8), static_cast<uint8_t>(color)}.packed();
        }
    model.weights.resize((pose + 1) * forms);
    const std::span<float> weights = std::span(model.weights).subspan(pose * forms);
    if (shapes) readShapes(rig, shapes->weights.bytes(), weights, shapes->before.bytes(), shapes->mix);
    else readShapes(rig, {}, weights);
    const bool measured = shapes || world.has<ScriptPose>(entity); // o arquivo não diz até onde ela chega
    if (measured || !model.reaches.empty()) model.reaches.resize(pose + 1);
    if (measured) model.reaches[pose] = reachOf(bones, model.spheres, weights, model.shapeReach);
    return static_cast<uint32_t>(pose);
}

Bounds SceneRenderer::bounds(StringId asset) { return model(asset).bounds; }

uint32_t SceneRenderer::load(const ImageData& image, bool color) { return device_.createTexture(image, {.srgb = color}).id; }

SceneRenderer::LoadedModel SceneRenderer::finish(StringId asset, LoadedFile&& file) {
    LoadedModel loaded;
    if (!file.error.empty()) {
        log::error("Modelo \"{}\": {}", asset.text(), file.error);
        loaded.bounds = kCubeBounds;
        loaded.parts.push_back({.mesh = cube_, .color = kMissing});
        return loaded;
    }
    ModelData& data = file.model;
    struct Pair { // a mesma imagem pode servir de cor e de dados; 0 = não carregada
        uint32_t color = 0;
        uint32_t data = 0;
    };
    std::vector<Pair> images(file.images.size());
    const auto use = [&](const std::optional<size_t>& index, bool color) -> uint32_t {
        if (!index) return 0;
        uint32_t& id = color ? images[*index].color : images[*index].data;
        if (id != 0) return id;
        const std::optional<PackedImage>& packed = file.packed[*index];
        id = packed ? device_.createTexture(*packed).id : load(*file.images[*index], color);
        return loaded.textures.emplace_back(id);
    };
    for (size_t i = 0; i < data.parts.size(); ++i) {
        const ModelPart& part = data.parts[i];
        loaded.parts.push_back({.mesh = data.rig ? renderer_.createMesh(part.mesh, part.skin, file.reach[i], part.shapeSlots, part.shapes)
                                                 : renderer_.createMesh(part.mesh),
                                .color = part.color,
                                .texture = use(part.image, true),
                                .normalMap = use(part.normalMap, false),
                                .surfaceMap = use(part.surfaceMap, false),
                                .roughness = part.roughness,
                                .metallic = part.metallic,
                                .glow = part.glow,
                                .tinted = part.tinted});
    }
    loaded.bounds = file.bounds;
    loaded.bones = std::move(file.bones);
    loaded.spheres = std::move(file.spheres);
    loaded.shapeReach = std::move(file.shapeReach);
    loaded.ragdoll = std::move(file.ragdoll);
    loaded.rig = std::move(data.rig);
    if (loaded.rig)
        for (const Shape& shape : loaded.rig->shapes) loaded.weights.push_back(shape.rest);
    return loaded;
}

uint32_t SceneRenderer::texture(StringId asset, bool color) {
    if (asset.empty()) return 0;
    if (asset.value() >= textures(color).size()) textures(color).resize(asset.value() + 1);
    Texture& cached = textures(color)[asset.value()];
    cached.usedAt = clock_;
    if (cached.state == Texture::State::Ready) return cached.id;
    const AssetLoader::Job job{color ? AssetLoader::Kind::Color : AssetLoader::Kind::Data, asset};
    if (!background_) {
        keepTexture(asset, color, loader_->now(job));
        return cached.id;
    }
    if (cached.state == Texture::State::None) {
        cached.state = Texture::State::Waiting;
        ++pending_;
        loader_->request(job);
    }
    ++missing_;
    return 0;
}

void SceneRenderer::keepTexture(StringId asset, bool color, const LoadedFile& file) {
    Texture& cached = textures(color)[asset.value()];
    if (cached.state == Texture::State::Waiting) --pending_;
    cached.state = Texture::State::Ready;
    cached.usedAt = clock_;
    if (file.error.empty()) cached.id = load(file.image, color);
    else log::error("Textura \"{}\": {}", asset.text(), file.error);
}

SceneDebris::Sources SceneRenderer::debrisSources() {
    return {.plan = [this](StringId asset) -> const RagdollPlan* {
                const LoadedModel& found = model(asset);
                return found.ragdoll && !found.ragdoll->parts.empty() ? &*found.ragdoll : nullptr;
            },
            .shards = [this](StringId asset, Vec3 scale, uint32_t pieces) { return shards(asset, scale, pieces); },
            .meshes = [this](StringId asset) {
                if (asset == StringId("cube")) return makeCube();
                const ModelData data = loadGlb(readFile(resolveInside(assetDir_, asset.text())));
                MeshData whole;
                for (const ModelPart& part : data.parts) {
                    const MeshData mesh = restMesh(data, part);
                    const auto base = static_cast<uint32_t>(whole.vertices.size());
                    whole.vertices.insert(whole.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
                    for (const uint32_t vertex : mesh.indices) whole.indices.push_back(base + vertex);
                }
                return whole;
            },
            .terrains = terrains_,
            .tiles = tiles_};
}

const std::vector<Shard>* SceneRenderer::shards(StringId asset, Vec3 scale, uint32_t pieces) {
    if (model(asset).rig) return nullptr;
    constexpr float kGrid = 50; // tamanhos quase iguais usam os mesmos pedaços
    const auto key = [&](float s) { return static_cast<int>(std::lround(std::clamp(s, -1e6f, 1e6f) * kGrid)); };
    std::unique_ptr<Shattered>& cached = shattered_[{asset.value(), key(scale.x), key(scale.y), key(scale.z), pieces}];
    if (cached) return cached->shards.empty() ? nullptr : &cached->shards;
    cached = std::make_unique<Shattered>();
    std::vector<MeshData> meshes;
    if (asset == StringId("cube")) {
        meshes.push_back(makeCube());
    } else {
        try {
            const ModelData data = loadGlb(readFile(resolveInside(assetDir_, asset.text())));
            for (const ModelPart& part : data.parts) meshes.push_back(restMesh(data, part));
        } catch (const std::exception&) { // model() já avisou
            return nullptr;
        }
    }
    cached->shards = shatter(meshes, scale, pieces);
    LoadedModel& whole = model(asset);
    whole.kept = true;
    for (const Shard& shard : cached->shards) {
        LoadedModel look;
        for (size_t i = 0; i < shard.outside.size() && i < whole.parts.size(); ++i) {
            if (shard.outside[i].indices.empty()) continue;
            Part part = whole.parts[i];
            part.mesh = renderer_.createMesh(shard.outside[i]);
            look.parts.push_back(part);
        }
        // Sempre por último, mesmo vazia: addChunks() a separa.
        look.parts.push_back({.mesh = shard.inside.indices.empty() ? MeshHandle{} : renderer_.createMesh(shard.inside), .color = kWhite, .roughness = 0.95f});
        cached->looks.push_back(std::move(look));
    }
    if (cached->shards.empty()) return nullptr;
    shardOwners_[&cached->shards] = cached.get();
    return &cached->shards;
}

void SceneRenderer::addChunks() {
    for (const SceneDebris::Chunk& chunk : debris_.chunks()) {
        const LoadedModel& look = shardOwners_.at(chunk.set)->looks[chunk.index];
        const uint32_t replacement = texture(chunk.model->texture, true);
        const uint32_t relief = chunk.material ? texture(chunk.material->normalMap, false) : 0;
        const std::span<const Part> parts = look.parts;
        addParts(parts.first(parts.size() - 1), 0, chunk.place, chunk.model->color, replacement, relief, chunk.material);
        if (parts.back().mesh.id != MeshHandle{}.id) addParts(parts.last(1), 0, chunk.place, chunk.inside, 0, 0, nullptr);
    }
}

void SceneRenderer::animate(World& world, float seconds, const PhysicsWorld* physics, uint32_t scene) {
    clock_ += seconds;
    sceneAge_ = scene_ != scene ? 0 : sceneAge_ + seconds;
    background_ = sceneAge_ > kOpening;
    finishLoads();
    forgetUnused();
    constexpr float kHour = 3600; // recomeça antes de perder precisão
    time_ = std::fmod(time_ + seconds, kHour);
    animation_.update(world, seconds);
    if (std::exchange(scene_, scene) != scene) debris_.clear();
    if (physics) {
        const auto ground = [&](Vec3 from, Vec3 path, Entity self) -> std::optional<GroundPoint> {
            const auto hit = physics->raycast(from, path, self);
            return hit ? std::optional(GroundPoint{hit->position, hit->normal}) : std::nullopt;
        };
        animation_.plantFeet(world, seconds, ground, [&](StringId asset) { return bounds(asset).low.y; });
        debris_.update(world, *physics, animation_, seconds);
    }
    flow(world, seconds);
    sprites_.update(world, seconds);
    particles_.update(world, seconds, [&](Entity entity) { return animation_.place(world, entity); });
}

// Soma aos poucos, em vez de multiplicar a velocidade pela hora: ao mudar de velocidade ou parar, a textura continua de onde está.
void SceneRenderer::flow(World& world, float seconds) {
    world.each<const Material>([&](Entity entity, const Material& material) {
        if (material.flowX == 0 && material.flowY == 0) return;
        if (entity.index >= flows_.size()) flows_.resize(entity.index + 1);
        Flow& flow = flows_[entity.index];
        if (flow.generation != entity.generation) flow = {.generation = entity.generation};
        const auto advance = [&](float& at, float speed) {
            at += speed * seconds;
            at -= std::floor(at);
            if (!(at >= 0 && at < 1)) at = 0; // arredondou para 1, ou a velocidade não é um número
        };
        advance(flow.x, material.flowX);
        advance(flow.y, material.flowY);
    });
}

uint32_t SceneRenderer::shiftOf(Entity entity) const {
    if (entity.index >= flows_.size() || flows_[entity.index].generation != entity.generation) return 0;
    return Instance::packShift(flows_[entity.index].x, flows_[entity.index].y);
}

void SceneRenderer::addParts(std::span<const Part> parts, uint32_t pose, const Transform& place, Color8 tint, uint32_t texture,
                             uint32_t relief, const Material* material, uint32_t studio, uint32_t shift) {
    const uint32_t mirrored = place.scale.x * place.scale.y * place.scale.z < 0 ? 1 : 0;
    for (const Part& part : parts) {
        Color8 color = part.color;
        if (part.tinted) color = multiply(color, {tint.r, tint.g, tint.b});
        if (material) color.a = static_cast<uint8_t>(std::lround(static_cast<float>(color.a) * unit(material->opacity)));
        auto& lists = color.a == 255 ? opaque_ : transparent_;
        const uint32_t list = part.mesh.id * 2 + mirrored;
        if (list >= lists.size()) lists.resize(list + 1);
        lists[list].push_back(
            {.position = place.position,
             .color = color.packed(),
             .rotation = place.rotation,
             .scale = place.scale,
             .texture = texture ? texture : part.texture,
             .surface = material ? Instance::packSurface(unit(material->roughness), unit(material->metallic), pose)
                                 : Instance::packSurface(part.roughness, part.metallic, pose),
             .glow = studio ? -static_cast<float>(studio) : material ? std::max(material->glow, 0.0f) : part.glow,
             .normalMap = static_cast<uint16_t>(relief ? relief : part.normalMap), // a placa guarda bem menos que 65536 texturas
             .surfaceMap = static_cast<uint16_t>(part.surfaceMap),
             .shift = shift});
    }
}

uint32_t SceneRenderer::addStudio(const Studio& studio) {
    const auto wide = [](Vec3 v) { return Vec4{v.x, v.y, v.z, 0}; };
    const auto light = [&](Vec3 toward, Vec3 color) {
        const float size = length(toward);
        return size > 0 ? StudioLights::Light{wide(toward * (1 / size)), wide(color)} : StudioLights::Light{};
    };
    studios_.push_back({wide(studio.ambient),
                        {light(studio.toward1, studio.color1), light(studio.toward2, studio.color2), light(studio.toward3, studio.color3)}});
    return static_cast<uint32_t>(studios_.size());
}

void SceneRenderer::addTerrains(World& world, Vec3 eye) {
    shownTerrains_.clear();
    terrainBatches_.clear();
    if (!terrains_) return;
    std::vector<Entity> owners;
    world.each<const Transform, const Terrain>([&](Entity entity, const Transform&, const Terrain& look) {
        TerrainPtr data = terrains_(look.asset);
        if (!data) return;
        const auto layer = [&](Color8 color, StringId image, StringId relief) {
            return GroundLayer{color, texture(image, true), texture(relief, false)};
        };
        const size_t before = missing_;
        const std::array layers{layer(look.color1, look.texture1, look.normalMap1), layer(look.color2, look.texture2, look.normalMap2),
                                              layer(look.color3, look.texture3, look.normalMap3), layer(look.color4, look.texture4, look.normalMap4)};
        if (missing_ != before) return; // as imagens dele ainda estão sendo lidas
        owners.push_back(entity);
        terrainBatches_.push_back({.data = data.get(),
                                   .origin = terrainOrigin(world, entity),
                                   .layers = {layers[0], layers[1], layers[2], layers[3]},
                                   .tile = look.tile,
                                   .roughness = look.roughness,
                                   .cliff = look.cliff,
                                   .cliffAngle = radians(look.cliffAngle)});
        shownTerrains_.push_back(std::move(data));
    });
    if (grass_.size() < owners.size()) grass_.resize(owners.size());
    for (std::vector<GrassLook>& looks : grass_) looks.clear();
    const auto find = [&](Entity entity) { return static_cast<size_t>(std::ranges::find(owners, terrainOf(world, entity)) - owners.begin()); };
    world.each<const Grass>([&](Entity entity, const Grass& grass) {
        const size_t ground = find(entity);
        if (ground == owners.size()) return;
        grass_[ground].push_back({.channel = grass.channel - 1, // 0 vira um canal que não existe
                                  .color = grass.color,
                                  .tipColor = grass.tipColor,
                                  .height = grass.height,
                                  .width = grass.width,
                                  .density = grass.density,
                                  .distance = grass.distance,
                                  .sway = grass.sway});
    });
    for (size_t i = 0; i < owners.size(); ++i) terrainBatches_[i].grass = grass_[i];

    plants_->begin();
    std::vector<PlantFields::Shown> shown;
    world.each<const Plants>([&](Entity entity, const Plants& plants) {
        const size_t ground = find(entity);
        if (ground == owners.size()) return;
        shown.clear();
        plants_->collect(entity, plants, *shownTerrains_[ground], terrainBatches_[ground].origin, eye, shown);
        if (shown.empty()) return;
        const Material* material = world.find<Material>(entity);
        const uint32_t relief = material ? texture(material->normalMap, false) : 0;
        const LoadedModel* plant = this->shown(plants.asset);
        if (!plant) return;
        for (const PlantFields::Shown& one : shown)
            addParts(plant->parts, 0, {one.position, one.rotation, Vec3{1, 1, 1} * one.size}, plants.color, 0, relief, material, 0, material ? shiftOf(entity) : 0);
    });
    plants_->end();
}

Transform SceneRenderer::spritePlace(const World& world, Entity entity, const Sprite& sprite, const Camera& camera) const {
    Transform place = animation_.place(world, entity);
    if (sprite.billboard || world.has<SpriteGait>(entity)) {
        place.rotation = axisAngle({0, 1, 0}, camera.yaw);
        if (camera.isFlat()) place.rotation = place.rotation * axisAngle({1, 0, 0}, camera.pitch); // também vista de cima
    }
    place.position += rotate(place.rotation, sprite.offset * place.scale);
    const Vec3 watched = camera.watched(), forward = camera.forward();
    place.position += (watched - forward * dot(watched, forward)) * sprite.follow;
    place.scale = {place.scale.x * sprite.width, place.scale.y * sprite.height, 1};
    return place;
}

Transform SceneRenderer::tilesPlace(const World& world, Entity entity, const Tiles& tiles, const TileMapData& map) const {
    Transform place = animation_.place(world, entity);
    place.scale = {place.scale.x * tiles.size * static_cast<float>(map.width()), place.scale.y * tiles.size * static_cast<float>(map.height()), 1};
    place.position += rotate(place.rotation, {place.scale.x * 0.5f, place.scale.y * 0.5f, 0});
    return place;
}

void SceneRenderer::addSprites(World& world, const Camera& camera) {
    const auto faded = [](Color8 color, float opacity) {
        color.a = static_cast<uint8_t>(std::lround(255 * unit(opacity)));
        return color;
    };
    const Vec3 right = camera.right(), up = cross(right, camera.forward());
    world.each<const Transform, const Sprite>([&](Entity entity, const Transform&, const Sprite& sprite) {
        if (hides(world, entity)) return;
        const Transform place = spritePlace(world, entity, sprite, camera);
        const SpritePlayer::Look look = sprites_.look(world, entity, sprite, right, up);
        const size_t before = missing_;
        const uint32_t image = texture(sprite.image, true);
        if (missing_ != before) return;
        spriteDraws_.push_back({.position = place.position,
                                .rotation = place.rotation,
                                .width = place.scale.x,
                                .height = place.scale.y,
                                .texture = image,
                                .color = faded(sprite.color, sprite.opacity),
                                .glow = sprite.glow,
                                .columns = sprite.columns,
                                .rows = sprite.rows,
                                .frame = look.frame,
                                .repeatX = std::max(sprite.repeatX, 0.01f),
                                .repeatY = std::max(sprite.repeatY, 0.01f),
                                .grid = {},
                                .flip = look.flip,
                                .smooth = sprite.smooth,
                                .additive = sprite.additive,
                                .layer = sprite.layer});
    });
    if (!tiles_) return;
    world.each<const Transform, const Tiles>([&](Entity entity, const Transform&, const Tiles& tiles) {
        TilesPtr map = hides(world, entity) ? nullptr : tiles_(tiles.asset);
        if (!map) return;
        const size_t before = missing_;
        const uint32_t image = texture(StringId(map->image()), true);
        if (missing_ != before) return;
        const Transform place = tilesPlace(world, entity, tiles, *map);
        spriteDraws_.push_back({.position = place.position,
                                .rotation = place.rotation,
                                .width = place.scale.x,
                                .height = place.scale.y,
                                .texture = image,
                                .color = faded(tiles.color, tiles.opacity),
                                .glow = tiles.glow,
                                .columns = map->columns(),
                                .rows = map->rows(),
                                .frame = 0,
                                .repeatX = static_cast<float>(map->width()),
                                .repeatY = static_cast<float>(map->height()),
                                .grid = {map->cells(), map->revision()},
                                .flip = false,
                                .smooth = tiles.smooth,
                                .layer = tiles.layer});
        shownTiles_.push_back(std::move(map));
    });
}

bool SceneRenderer::hides(const World& world, Entity entity) const {
    if (hidden_ == Entity{}) return false;
    while (entity != hidden_) {
        const Parent* parent = world.find<Parent>(entity);
        if (!parent) return false;
        entity = parent->entity;
    }
    return true;
}

RenderStats SceneRenderer::render(rhi::CommandList& commands, const Camera& camera, const SceneSettings& settings,
                                  World& world, const RenderTarget& target, Entity hidden,
                                  std::span<const Instance> solid, std::span<const Instance> overlay) {
    hidden_ = world.alive(hidden) ? hidden : Entity{};
    studios_.clear();
    for (auto* lists : {&opaque_, &transparent_})
        for (auto& list : *lists) list.clear();
    for (const std::unique_ptr<LoadedModel>& loaded : models_) // sobra só a pose de repouso
        if (loaded && loaded->rig) {
            loaded->bones.resize(loaded->rig->bones.size());
            loaded->weights.resize(loaded->rig->shapes.size());
            loaded->paints.clear();
            loaded->tints.clear();
            loaded->reaches.clear();
        }
    world.each<Transform, Model>([&](Entity entity, const Transform&, const Model& appearance) {
        if (hides(world, entity) || world.has<Broken>(entity)) return;
        const size_t before = missing_;
        const Material* material = world.find<Material>(entity);
        const auto screen = std::ranges::find(screens_, entity, &Screen::entity);
        const uint32_t replacement = screen != screens_.end() ? screen->texture.id : texture(appearance.texture, true);
        const uint32_t relief = material ? texture(material->normalMap, false) : 0;
        LoadedModel* found = shown(appearance.asset);
        if (missing_ != before) return; // aparece quando tudo dele estiver pronto
        const Transform place = animation_.modelPlace(world, entity);
        const uint32_t pose = found->rig ? addPose(*found, world, entity, appearance.paint.text()) : 0;
        const Studio* studio = world.find<Studio>(entity);
        addParts(found->parts, pose, place, appearance.color, replacement, relief, material, studio ? addStudio(*studio) : 0, material ? shiftOf(entity) : 0);
    });
    addChunks();
    addTerrains(world, camera.watched());
    spriteDraws_.clear();
    shownTiles_.clear();
    addSprites(world, camera);
    const auto collect = [&](const std::vector<std::vector<Instance>>& lists, std::vector<Batch>& batches) {
        batches.clear();
        for (uint32_t i = 0; i < lists.size(); ++i) {
            if (lists[i].empty()) continue;
            const uint32_t id = i / 2;
            const LoadedModel* owner = id < meshOwners_.size() ? meshOwners_[id] : nullptr;
            Batch& batch = batches.emplace_back(Batch{.mesh = {id}, .instances = lists[i], .mirrored = i % 2 == 1});
            if (!owner) continue;
            batch.bones = owner->bones;
            batch.boneCount = static_cast<uint32_t>(owner->rig->bones.size());
            batch.paints = owner->paints;
            batch.tints = owner->tints;
            batch.weights = owner->weights;
            batch.shapeCount = static_cast<uint32_t>(owner->rig->shapes.size());
            batch.reaches = owner->reaches;
        }
    };
    const auto addBoxes = [&](std::vector<std::vector<Instance>>& lists, std::span<const Instance> boxes) {
        if (boxes.empty()) return;
        const uint32_t list = cube_.id * 2;
        if (lists.size() <= list) lists.resize(list + 1);
        lists[list].insert(lists[list].end(), boxes.begin(), boxes.end());
    };
    addBoxes(opaque_, solid);
    addBoxes(transparent_, overlay);
    collect(opaque_, opaqueBatches_);
    collect(transparent_, transparentBatches_);

    // Uma luminária não pode apagar a luz que está dentro dela.
    const auto clearance = [&](const World& from, Entity entity, Vec3 center) {
        const Model* own = from.find<Model>(entity);
        if (!own) return 0.0f;
        const LoadedModel* look = shown(own->asset);
        if (!look) return 0.0f;
        const Bounds& box = look->bounds;
        const Transform place = animation_.modelPlace(from, entity);
        float farthest = 0;
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 point{corner & 1 ? box.high.x : box.low.x, corner & 2 ? box.high.y : box.low.y,
                             corner & 4 ? box.high.z : box.low.z};
            farthest = std::max(farthest, length(place.position + rotate(place.rotation, point * place.scale) - center));
        }
        return farthest;
    };
    lamps_.clear();
    world.each<Transform, Light>([&](Entity entity, const Transform&, const Light& light) {
        if (!(light.intensity > 0) || !(light.range > 0)) return;
        const Transform place = animation_.place(world, entity);
        lamps_.push_back({.position = place.position,
                          .range = light.range,
                          .color = toLinear(light.color) * light.intensity,
                          .direction = rotate(place.rotation, {0, 0, -1}),
                          .angle = radians(std::clamp(light.angle, 0.0f, 360.0f)),
                          .shadow = light.shadow,
                          .clearance = clearance(world, entity, place.position),
                          .painted = std::max(light.painted, 0.0f),
                          .size = std::max(light.size, 0.0f)});
    });

    particleBatches_.clear();
    for (const SceneParticles::Cloud& cloud : particles_.clouds()) {
        const Particles& look = cloud.look;
        const auto faded = [](Color8 color, float opacity) {
            color.a = static_cast<uint8_t>(std::lround(255 * unit(opacity)));
            return color;
        };
        const size_t before = missing_;
        const uint32_t image = texture(look.texture, true);
        if (missing_ != before) continue;
        particleBatches_.push_back({.particles = cloud.particles,
                                    .motion = cloud.motion,
                                    .bounds = cloud.bounds,
                                    .size = look.size,
                                    .endSize = look.endSize,
                                    .color = faded(look.color, look.opacity),
                                    .endColor = faded(look.endColor, look.endOpacity),
                                    .glow = std::max(look.glow, 0.0f),
                                    .stretch = std::max(look.stretch, 0.0f),
                                    .texture = image});
    }

    Environment environment;
    environment.sun = {settings.sunDirection, settings.sunColor};
    environment.sky = settings.skyColor;
    environment.horizon = settings.horizonColor;
    environment.ambientSky = settings.ambientSky;
    environment.ambientGround = settings.ambientGround;
    environment.indirect = std::max(settings.indirectLight, 0.0f);
    environment.shadowDistance = settings.shadowDistance;
    environment.fogDistance = settings.fogDistance;
    environment.exposure = settings.exposure;
    environment.bloom = settings.bloom;
    return renderer_.render(commands, {.camera = camera,
                                       .environment = environment,
                                       .batches = opaqueBatches_,
                                       .transparent = transparentBatches_,
                                       .lamps = lamps_,
                                       .particles = particleBatches_,
                                       .terrains = terrainBatches_,
                                       .sprites = spriteDraws_,
                                       .studios = studios_,
                                       .time = time_,
                                       .scene = scene_,
                                       .target = target});
}

} // namespace eng
