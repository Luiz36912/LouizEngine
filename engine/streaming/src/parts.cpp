#include <engine/streaming/parts.h>

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace eng {
namespace {

uint32_t countNetworked(const Json& entities) {
    uint32_t count = 0;
    for (const Json& entity : entities.items()) {
        if (const Json* networked = entity.find("networked"); networked && networked->boolean()) ++count;
        if (const Json* components = entity.find("components"); components && components->find("Part"))
            throw std::runtime_error("uma parte não pode ter outras dentro");
        if (const Json* children = entity.find("children")) count += countNetworked(*children);
    }
    return count;
}

} // namespace

void registerStreamingComponents(Registry& registry) { registry.add<WorldPart>("Part"); }

uint32_t PartFiles::networkedIn(const WorldPart& part) {
    const std::string& file = part.scene.text();
    if (!(std::min({part.size.x, part.size.y, part.size.z}) > 0)) throw std::runtime_error("Part.size precisa ser maior que zero");
    if (const auto known = counts_.find(file); known != counts_.end()) return known->second;
    const auto text = scenes_.find(file);
    if (text == scenes_.end()) throw std::runtime_error(std::format("Part.scene: não existe scenes/{}", file));
    try {
        const Json root = Json::parse(text->second);
        Json expanded = Json::array();
        for (const Json& entity : sceneEntities(root).items()) expanded.push(objects_.expand(entity));
        return counts_[file] = countNetworked(expanded);
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::format("scenes/{}: {}", file, error.what()));
    }
}

std::vector<PartPlan> PartFiles::plan(const Scene& scene) {
    std::vector<PartPlan> parts;
    uint32_t next = scene.networkedCount + 1;
    scene.world.eachEntity([&](Entity entity) {
        const WorldPart* part = scene.world.find<WorldPart>(entity);
        if (!part) return;
        const uint32_t count = networkedIn(*part);
        parts.push_back({entity, part->scene.text(), worldTransform(scene.world, entity), part->size, next, count});
        next += count;
    });
    return parts;
}

float distanceTo(const PartPlan& part, Vec3 point) {
    const Vec3 scale = part.place.scale;
    const Vec3 local = rotate(inverse(part.place.rotation), point - part.place.position);
    const Vec3 half{part.size.x * std::abs(scale.x) * 0.5f, part.size.y * std::abs(scale.y) * 0.5f, part.size.z * std::abs(scale.z) * 0.5f};
    const Vec3 beyond{std::max(std::abs(local.x) - half.x, 0.0f), std::max(std::abs(local.y - half.y) - half.y, 0.0f),
                      std::max(std::abs(local.z) - half.z, 0.0f)};
    return length(beyond);
}

} // namespace eng
