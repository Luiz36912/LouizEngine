#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>

#include <algorithm>
#include <cmath>

namespace eng {

void register2dComponents(Registry& registry) {
    registry.add<Sprite>("Sprite");
    registry.add<SpriteGait>("SpriteGait");
    registry.add<Tiles>("Tiles");
}

TileSpot cellAt(const World& world, Entity entity, const TileMapData& map, Vec3 position) {
    constexpr float kFar = 1e6f; // cabe em um int
    const Transform place = worldTransform(world, entity);
    const Vec3 at = rotate(inverse(place.rotation), position - place.position);
    const float size = world.find<Tiles>(entity)->size;
    const auto cell = [&](float value, float scale) {
        const float index = std::floor(value / (size * scale));
        return std::isfinite(index) ? static_cast<int>(std::clamp(index, -kFar, kFar)) : -1;
    };
    TileSpot spot{entity, cell(at.x, place.scale.x), cell(at.y, place.scale.y)};
    spot.tile = map.tile(spot.x, spot.y);
    spot.kind = map.kindOf(spot.tile);
    return spot;
}

std::optional<TileSpot> tileAt(World& world, const TilesSource& maps, Vec3 position) {
    std::optional<TileSpot> best;
    int32_t bestLayer = 0;
    if (!maps) return best;
    world.each<const Transform, const Tiles>([&](Entity entity, const Transform&, const Tiles& tiles) {
        const TilesPtr map = maps(tiles.asset);
        if (!map) return;
        const TileSpot spot = cellAt(world, entity, *map, position);
        if (spot.tile == 0) return;
        const bool blocks = spot.kind != TileKind::Air;
        const bool bestBlocks = best && best->kind != TileKind::Air;
        if (best && (blocks != bestBlocks ? bestBlocks : bestLayer >= tiles.layer)) return;
        best = spot;
        bestLayer = tiles.layer;
    });
    return best;
}

const char* nameOf(TileKind kind) {
    switch (kind) {
    case TileKind::Air: break;
    case TileKind::Solid: return "solid";
    case TileKind::Platform: return "platform";
    case TileKind::RampRight: return "rampRight";
    case TileKind::RampLeft: return "rampLeft";
    }
    return "air";
}

} // namespace eng
