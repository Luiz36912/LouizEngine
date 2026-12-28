#include "plant_fields.h"

#include <algorithm>
#include <limits>
#include <optional>

namespace eng {
namespace {

constexpr uint32_t kCells = 8; // de scatter(), por lado de um bloco

} // namespace

void PlantFields::end() {
    std::erase_if(fields_, [&](const auto& entry) { return entry.second.stamp != stamp_; });
}

void PlantFields::build(Field& field, const TerrainData& terrain, uint32_t x, uint32_t z) {
    Block& block = field.blocks[size_t{z} * field.side + x];
    block.spots.clear();
    scatter(terrain, field.rule, {x * kCells, z * kCells, (x + 1) * kCells, (z + 1) * kCells}, block.spots);
    block.range = {std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()};
    for (const PlantSpot& spot : block.spots)
        block.range = {std::min(block.range.low, spot.position.y), std::max(block.range.high, spot.position.y)};
}

void PlantFields::collect(Entity entity, const Plants& plants, const TerrainData& terrain, Vec3 origin, Vec3 eye,
                          std::vector<Shown>& shown) {
    if (!(plants.distance > 0)) return;
    Field& field = fields_[entity.index];
    field.stamp = stamp_;
    const ScatterRule rule = scatterRule(plants);
    std::optional<GridRect> changed;
    if (field.entity == entity && field.rule == rule) changed = terrain.changedSince(field.revision);
    if (!changed) {
        const uint32_t cells = scatterSide(terrain, rule);
        field = {entity, rule, 0, stamp_, (cells + kCells - 1) / kCells, scatterSpacing(terrain, rule) * kCells, {}};
        field.blocks.resize(size_t{field.side} * field.side);
        changed = terrain.whole();
    }
    field.revision = terrain.revision();
    const float half = terrain.width() * 0.5f;
    if (!changed->empty()) {
        // Um ponto influi também nos quadrados vizinhos.
        const auto block = [&](uint32_t point, float extra) {
            const float at = (static_cast<float>(point) + extra) * terrain.cell() / field.blockSize;
            return static_cast<uint32_t>(std::clamp(at, 0.0f, static_cast<float>(field.side - 1)));
        };
        for (uint32_t z = block(changed->z0, -2); z <= block(changed->z1, 1); ++z)
            for (uint32_t x = block(changed->x0, -2); x <= block(changed->x1, 1); ++x) build(field, terrain, x, z);
    }

    const Vec3 from = eye - origin;
    const auto index = [&](float v) { return static_cast<uint32_t>(std::clamp((v + half) / field.blockSize, 0.0f, static_cast<float>(field.side - 1))); };
    for (uint32_t z = index(from.z - plants.distance); z <= index(from.z + plants.distance); ++z)
        for (uint32_t x = index(from.x - plants.distance); x <= index(from.x + plants.distance); ++x) {
            const Block& block = field.blocks[size_t{z} * field.side + x];
            if (block.spots.empty() || from.y - block.range.high > plants.distance || block.range.low - from.y > plants.distance) continue;
            for (const PlantSpot& spot : block.spots) {
                const float left = 1 - length(spot.position - from) / plants.distance;
                if (left <= 0) continue;
                shown.push_back({origin + spot.position, axisAngle({0, 1, 0}, spot.turn), spot.size * std::min(left * 10, 1.0f)});
            }
        }
}

} // namespace eng
