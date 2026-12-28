#include "surroundings.h"

#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>

namespace eng {

void Surroundings::remove(const Copy& copy) {
    copy_.destroy(copy.entity);
    if (copy.ground != Entity{}) copy_.destroy(copy.ground);
}

void Surroundings::add(World& world, Entity source) {
    Copy copy{.source = source, .entity = copy_.create(), .seen = stamp_};
    Body body = world.get<Body>(source);
    if (body.motion == StringId("dynamic")) body.motion = StringId("kinematic"); // quem o move é o servidor
    body.flat = false;
    copy_.add<Transform>(copy.entity, worldTransform(world, source));
    if (body.shape == StringId("model"))
        if (const Model* model = world.find<Model>(source)) copy_.add<Model>(copy.entity, *model);
    if (const Tiles* tiles = world.find<Tiles>(source)) copy_.add<Tiles>(copy.entity, *tiles);
    if (const Terrain* terrain = world.find<Terrain>(source)) {
        copy_.add<Terrain>(copy.entity, *terrain);
    } else if (const Entity ground = terrainOf(world, source);
               ground != Entity{} && (body.shape == StringId("terrain") || body.shape == StringId("plants"))) {
        copy.ground = copy_.create();
        copy_.add<Transform>(copy.ground, worldTransform(world, ground));
        copy_.add<Terrain>(copy.ground, world.get<Terrain>(ground));
        copy_.get<Transform>(copy.entity) = {};
        setParent(copy_, copy.entity, copy.ground);
    }
    if (const Plants* plants = world.find<Plants>(source)) copy_.add<Plants>(copy.entity, *plants);
    copy_.add<Body>(copy.entity, body);
    copies_[source.index] = copy;
}

bool Surroundings::refresh(World& world, const PhysicsWorld& physics, std::span<const Box> areas) {
    ++stamp_;
    for (const Box& area : areas)
        for (const Entity entity : physics.bodiesIn(area)) {
            const auto found = copies_.find(entity.index);
            if (found != copies_.end() && found->second.source == entity) {
                found->second.seen = stamp_;
                continue;
            }
            if (!world.has<Body>(entity) || !world.has<Transform>(entity)) continue;
            if (found != copies_.end()) remove(found->second);
            add(world, entity);
        }
    bool lost = false;
    std::erase_if(copies_, [&](const auto& entry) {
        if (entry.second.seen == stamp_) return false;
        remove(entry.second);
        lost = true;
        return true;
    });
    return lost;
}

void Surroundings::follow(const World& world) {
    for (const auto& [index, copy] : copies_) {
        if (copy.ground != Entity{} || !world.alive(copy.source)) continue;
        copy_.get<Transform>(copy.entity) = worldTransform(world, copy.source);
    }
}

void Surroundings::clear() {
    for (const auto& [index, copy] : copies_) remove(copy);
    copies_.clear();
}

} // namespace eng
