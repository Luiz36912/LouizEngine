#include "part_preview.h"

#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene/scene.h>

#include <exception>

namespace eng {

ObjectId ownerOf(const SceneDocument& scene, Entity entity) {
    const PartContent* content = scene.world().find<PartContent>(entity);
    return content ? content->holder : scene.object(entity);
}

void PartPreview::update(Workspace& workspace) {
    SceneDocument& scene = workspace.document;
    World& world = scene.world();
    std::erase_if(shown_, [&](const auto& entry) {
        const auto& [object, shown] = entry;
        const WorldPart* part = scene.exists(object) ? world.find<WorldPart>(scene.entity(object)) : nullptr;
        if (part && part->scene == shown.part.scene) return false;
        destroyTrees(world, shown.entities);
        return true;
    });

    std::vector<ObjectId> added;
    world.each<const WorldPart>([&](Entity entity, const WorldPart& part) {
        const ObjectId object = scene.object(entity);
        const Transform place = worldTransform(world, entity);
        const auto found = shown_.find(object);
        if (found == shown_.end()) {
            shown_[object] = {.part = part, .place = place, .entities = {}, .roots = {}};
            added.push_back(object);
        } else if (!(found->second.place == place)) {
            found->second.place = place;
            for (const auto& [root, local] : found->second.roots) world.get<Transform>(root) = combine(place, local);
        }
    });
    for (const ObjectId object : added) {
        Shown& shown = shown_[object];
        if (shown.part.scene.empty()) continue;
        try {
            const auto text = workspace.game.scenes.find(shown.part.scene.text());
            PartFiles(workspace.game.scenes, workspace.game.objects).check(shown.part);
            Scene part = loadPart(scene.registry(), text->second, scene.objects(), {}, 1);
            shown.entities = adopt(world, std::move(part.world));
        } catch (const std::exception& error) {
            log::error("{}: {}", scene.name(object), error.what());
            continue;
        }
        for (const Entity entity : shown.entities) {
            world.add<PartContent>(entity, {object});
            if (world.has<Parent>(entity) || !world.has<Transform>(entity)) continue;
            Transform& local = world.get<Transform>(entity);
            shown.roots.emplace_back(entity, local);
            local = combine(shown.place, local);
        }
    }
}

} // namespace eng
