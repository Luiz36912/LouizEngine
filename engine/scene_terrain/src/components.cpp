#include <engine/scene/components.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_terrain/components.h>

#include <algorithm>
#include <cmath>

namespace eng {

void registerTerrainComponents(Registry& registry) {
    registry.add<Terrain>("Terrain");
    registry.add<Grass>("Grass");
    registry.add<Plants>("Plants");
}

ScatterRule scatterRule(const Plants& plants) {
    return {.channel = plants.channel - 1, // 0 vira um canal que não existe
            .spacing = plants.spacing,
            .minSize = plants.minSize,
            .maxSize = plants.maxSize,
            .maxSlope = plants.maxSlope,
            .sink = plants.sink,
            .seed = plants.seed};
}

Entity terrainOf(const World& world, Entity entity) {
    while (!world.has<Terrain>(entity)) {
        const Parent* parent = world.find<Parent>(entity);
        if (!parent) return {};
        entity = parent->entity;
    }
    return entity;
}

Vec3 terrainOrigin(const World& world, Entity terrain) { return worldTransform(world, terrain).position; }

// A mesma conta de shaders/terrain.slang.
std::array<float, TerrainData::kChannels> shownGround(const Terrain& terrain, const TerrainData& data, float x, float z) {
    std::array<float, TerrainData::kChannels> result = data.groundAt(x, z);
    if (terrain.cliff == 0 || terrain.cliff > TerrainData::kChannels) return result;
    const float angle = std::acos(std::clamp(data.normalAt(x, z).y, 0.0f, 1.0f)) - radians(terrain.cliffAngle);
    const float t = std::clamp(angle / radians(8) + 0.5f, 0.0f, 1.0f);
    const float steep = t * t * (3 - 2 * t);
    for (float& part : result) part *= 1 - steep;
    result[terrain.cliff - 1] += steep;
    return result;
}

std::optional<TerrainSpot> terrainAt(World& world, const TerrainSource& terrains, Vec3 position) {
    std::optional<TerrainSpot> best;
    if (!terrains) return best;
    world.each<const Transform, const Terrain>([&](Entity entity, const Transform&, const Terrain& terrain) {
        const TerrainPtr data = terrains(terrain.asset);
        if (!data) return;
        const Vec3 at = position - terrainOrigin(world, entity);
        if (!data->contains(at.x, at.z)) return;
        const float height = position.y - at.y + data->heightAt(at.x, at.z);
        if (best && best->height >= height) return;
        const auto parts = shownGround(terrain, *data, at.x, at.z);
        best = {entity, height, data->normalAt(at.x, at.z), static_cast<uint32_t>(std::ranges::max_element(parts) - parts.begin()) + 1};
    });
    return best;
}

} // namespace eng
