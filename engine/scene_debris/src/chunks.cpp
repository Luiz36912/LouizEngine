#include "chunks.h"

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <string>
#include <string_view>

namespace eng {
namespace {
constexpr std::string_view kPrefix = "#pedaço/"; // não é nome de arquivo
constexpr size_t kMostPieces = 600; // ao todo; os mais antigos somem
constexpr float kVanish = 0.5f;     // segundos encolhendo
constexpr float kDensity = 100;
} // namespace

bool Chunks::isShard(StringId asset) { return asset.text().starts_with(kPrefix); }

MeshData Chunks::shardMesh(StringId asset) const {
    const std::string& name = asset.text();
    size_t number = 0;
    std::from_chars(name.data() + kPrefix.size(), name.data() + name.size(), number);
    const auto& [set, index] = meshes_.at(number);
    const Shard& shard = (*set)[index];
    MeshData whole = shard.inside;
    for (const MeshData& part : shard.outside) {
        const auto base = static_cast<uint32_t>(whole.vertices.size());
        whole.vertices.insert(whole.vertices.end(), part.vertices.begin(), part.vertices.end());
        for (const uint32_t vertex : part.indices) whole.indices.push_back(base + vertex);
    }
    return whole;
}

void Chunks::prepare(World& world) {
    world.each<const Breakable, const Model>([&](Entity entity, const Breakable& breakable, const Model& model) {
        shards_(model.asset, worldTransform(world, entity).scale, breakable.pieces);
    });
}

void Chunks::start(World& world) {
    std::erase_if(known_, [&](const auto& entity) { return !world.alive({entity.first, entity.second}); });
    std::vector<Entity> fresh;
    world.each<const Broken, const Model>([&](Entity entity, const Broken&, const Model&) {
        if (known_.emplace(entity.index, entity.generation).second) fresh.push_back(entity);
    });
    for (const Entity entity : fresh) {
        const Broken broken = world.get<Broken>(entity);
        const Breakable* breakable = world.find<Breakable>(entity);
        const Breakable look = breakable ? *breakable : Breakable{};
        Thing thing{.source = entity, .model = world.get<Model>(entity), .material = {}, .inside = look.inside, .left = look.seconds};
        if (const Material* material = world.find<Material>(entity)) thing.material = *material;
        const Transform place = modelTransform(worldTransform(world, entity), thing.model);
        thing.set = shards_(thing.model.asset, place.scale, look.pieces);
        if (!thing.set) continue;
        for (size_t i = 0; i < thing.set->size(); ++i) {
            const Shard& shard = (*thing.set)[i];
            StringId& name = names_[{thing.set, i}];
            if (name.empty()) {
                name = StringId(std::format("{}{}", kPrefix, meshes_.size()));
                meshes_.emplace_back(thing.set, i);
            }
            Piece piece{.entity = bodies_.create(), .index = i, .before = {place.position + rotate(place.rotation, shard.center), place.rotation}};
            bodies_.add<Transform>(piece.entity, piece.before);
            bodies_.add<Model>(piece.entity, {.asset = name});
            bodies_.add<Body>(piece.entity, {.motion = StringId("dynamic"), .shape = StringId("model"), .size = {1, 1, 1}, .offset = {},
                                             .mass = std::max(shard.volume * kDensity, 0.05f), .friction = 0.7f, .bounce = 0.1f,
                                             .trigger = false, .hitSound = {}, .flat = false, .mesh = {}, .stops = StringId("all")});
            // Quem está mais perto da batida sai mais depressa.
            const Vec3 away = piece.before.position - broken.point;
            const float distance = length(away);
            const Vec3 way = distance > 1e-3f ? away * (1 / distance) : Vec3{0, 1, 0};
            physics_.setVelocity(piece.entity, broken.velocity + (way + Vec3{0, 0.3f, 0}) * (broken.force / (0.7f + 0.3f * distance)));
            thing.pieces.push_back(piece);
        }
        broken_.push_back(std::move(thing));
    }
    while (pieceCount() > kMostPieces && broken_.size() > 1) {
        drop(broken_.front());
        broken_.pop_front();
    }
}

void Chunks::drop(const Thing& thing) {
    for (const Piece& piece : thing.pieces) bodies_.destroy(piece.entity);
}

void Chunks::beforeStep() {
    for (Thing& thing : broken_)
        for (Piece& piece : thing.pieces) piece.before = bodies_.get<Transform>(piece.entity);
}

void Chunks::present(float alpha, float seconds) {
    std::erase_if(broken_, [&](Thing& thing) {
        thing.left -= seconds;
        if (thing.left > 0) return false;
        drop(thing);
        return true;
    });
    shown_.clear();
    for (const Thing& thing : broken_) {
        const float size = std::clamp(thing.left / kVanish, 0.0f, 1.0f);
        for (const Piece& piece : thing.pieces) {
            const Transform& now = bodies_.get<Transform>(piece.entity);
            shown_.push_back({.set = thing.set,
                              .index = piece.index,
                              .place = {blend(piece.before.position, now.position, alpha), blend(piece.before.rotation, now.rotation, alpha),
                                        {size, size, size}},
                              .model = &thing.model,
                              .material = thing.material ? &*thing.material : nullptr,
                              .inside = thing.inside});
        }
    }
}

void Chunks::addAreas(std::vector<Box>& areas) const {
    for (const Thing& thing : broken_)
        for (const Piece& piece : thing.pieces) { // eles se espalham: uma área para cada
            const Vec3 p = bodies_.get<Transform>(piece.entity).position;
            const Vec3 q = p + (p - piece.before.position) * 8; // até a próxima busca
            const Vec3 margin{0.8f, 0.8f, 0.8f};
            areas.push_back({Vec3{std::min(p.x, q.x), std::min(p.y, q.y), std::min(p.z, q.z)} - margin,
                             Vec3{std::max(p.x, q.x), std::max(p.y, q.y), std::max(p.z, q.z)} + margin});
        }
}

void Chunks::wake() {
    for (const Thing& thing : broken_)
        for (const Piece& piece : thing.pieces) physics_.addImpulse(piece.entity, {0, -0.001f, 0});
}

void Chunks::clear() {
    for (const Thing& thing : broken_) drop(thing);
    broken_.clear();
    shown_.clear();
}

size_t Chunks::pieceCount() const {
    size_t count = 0;
    for (const Thing& thing : broken_) count += thing.pieces.size();
    return count;
}

} // namespace eng
