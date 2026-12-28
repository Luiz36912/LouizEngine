#include <engine/scene/hierarchy.h>

#include <span>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace eng {

Transform combine(const Transform& parent, const Transform& child) {
    return {parent.position + rotate(parent.rotation, parent.scale * child.position),
            parent.rotation * child.rotation, parent.scale * child.scale};
}

Transform relativeTo(const Transform& parent, const Transform& world) {
    const auto inverted = [](float value) { return value == 0 ? 0 : 1 / value; };
    const Vec3 shrink{inverted(parent.scale.x), inverted(parent.scale.y), inverted(parent.scale.z)};
    const Quat back = inverse(parent.rotation);
    return {rotate(back, world.position - parent.position) * shrink, back * world.rotation, world.scale * shrink};
}

Transform worldTransform(const World& world, Entity entity) {
    const Transform* own = world.find<Transform>(entity);
    Transform result = own ? *own : Transform{};
    const Parent* parent = world.find<Parent>(entity);
    while (parent) { // setParent() garante que não há ciclo
        if (const Transform* above = world.find<Transform>(parent->entity)) result = combine(*above, result);
        parent = world.find<Parent>(parent->entity);
    }
    return result;
}

Transform modelTransform(const Transform& place, const Model& model) {
    if (model.offset == Vec3{} && model.rotation == Quat{}) return place;
    return combine(place, {model.offset, model.rotation});
}

void setParent(World& world, Entity child, Entity parent) {
    if (!world.alive(parent)) {
        world.remove<Parent>(child);
        return;
    }
    for (Entity ancestor = parent;;) {
        if (ancestor == child) throw std::logic_error("uma entidade não pode ser pai de si mesma");
        const Parent* above = world.find<Parent>(ancestor);
        if (!above) break;
        ancestor = above->entity;
    }
    world.add<Parent>(child, {parent});
}

std::vector<Entity> treeOf(World& world, Entity root) {
    std::vector<Entity> result{root};
    for (size_t i = 0; i < result.size(); ++i) {
        const Entity current = result[i];
        world.each<Parent>([&](Entity entity, const Parent& parent) {
            if (parent.entity == current) result.push_back(entity);
        });
    }
    return result;
}

void destroyTree(World& world, Entity root) {
    for (const Entity entity : treeOf(world, root)) world.destroy(entity);
}

void destroyTrees(World& world, std::span<const Entity> roots) {
    std::unordered_set<uint32_t> doomed;
    std::vector<Entity> all;
    const auto add = [&](Entity entity) { return world.alive(entity) && doomed.insert(entity.index).second && (all.push_back(entity), true); };
    for (const Entity root : roots) add(root);
    for (bool more = !all.empty(); more;) { // um nível por volta
        more = false;
        world.each<const Parent>([&](Entity entity, const Parent& parent) {
            if (doomed.contains(parent.entity.index) && world.alive(parent.entity)) more |= add(entity);
        });
    }
    for (const Entity entity : all) world.destroy(entity);
}

} // namespace eng
