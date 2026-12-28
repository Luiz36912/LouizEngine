#include "walk_overlay.h"

#include <engine/core/color.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace eng {
namespace {

constexpr int kReach = 4;        // ladrilhos para cada lado
constexpr uint32_t kPerFrame = 6; // calculados por quadro, para o editor não travar
constexpr float kLift = 0.04f;   // acima do chão

} // namespace

WalkOverlay::WalkOverlay(World& world, PhysicsWorld::MeshSource meshes, TerrainSource terrains, TilesSource tiles)
    : physics_(world, PhysicsWorld::Mode::Follow, std::move(meshes), std::move(terrains), std::move(tiles)) {
    physics_.takeStillChanges(); // daqui em diante, anota
}

std::span<const Instance> WalkOverlay::update(const Character& character, Vec3 center) {
    physics_.refresh();
    const WalkerSize size = walkerSize(character);
    if (!map_ || !(map_->size() == size)) {
        map_.emplace(size, obstaclesOf(physics_));
        pending_ = true;
    }
    for (const Box& change : physics_.takeStillChanges()) {
        map_->changed(change);
        pending_ = true;
    }
    const float width = map_->cellSize() * WalkMap::kTile;
    const auto tile = [&](float v) { return static_cast<int32_t>(std::floor(std::clamp(v, -1e4f, 1e4f) / width)); };
    const int32_t x = tile(center.x), z = tile(center.z);
    pending_ |= x != tileX_ || z != tileZ_;
    tileX_ = x;
    tileZ_ = z;
    if (pending_) rebuild();
    return shown_;
}

void WalkOverlay::add(const WalkMap::Region& region, float x0, float z0, float x1, float z1, float height) {
    constexpr float kGap = 0.02f; // deixa ver a divisão
    // Cores vizinhas diferentes separam as regiões.
    const bool odd = ((region.x0 / WalkMap::kRegion + region.z0 / WalkMap::kRegion) & 1) != 0;
    const Color8 color = odd ? Color8{40, 170, 255, 110} : Color8{60, 210, 235, 110};
    shown_.push_back({.position = {(x0 + x1) * 0.5f, height + kLift, (z0 + z1) * 0.5f},
                      .color = color.packed(),
                      .scale = {x1 - x0 - kGap, 0.01f, z1 - z0 - kGap},
                      .glow = 0.6f});
}

void WalkOverlay::rebuild() {
    shown_.clear();
    pending_ = false;
    const uint32_t before = map_->built();
    const float cell = map_->cellSize();
    for (int ring = 0; ring <= kReach; ++ring) // do mais perto para o mais longe
        for (int dz = -ring; dz <= ring; ++dz)
            for (int dx = -ring; dx <= ring; dx += std::abs(dz) == ring ? 1 : std::max(ring * 2, 1)) {
                if (map_->built() - before >= kPerFrame) {
                    pending_ = true; // continua no próximo quadro
                    return;
                }
                const WalkMap::Tile& tile = map_->tile(tileX_ + dx, tileZ_ + dz);
                for (uint32_t index = 0; index < tile.regions.size(); ++index) {
                    const WalkMap::Region& region = tile.regions[index];
                    const auto heightAt = [&](int32_t x, int32_t z) {
                        for (const WalkMap::Floor& floor : map_->column(x, z))
                            if (floor.region == index) return floor.height;
                        return region.height;
                    };
                    bool level = true;
                    for (int32_t z = region.z0; z < region.z1 && level; ++z)
                        for (int32_t x = region.x0; x < region.x1 && level; ++x) level = std::abs(heightAt(x, z) - region.height) < 0.02f;
                    if (level) {
                        add(region, static_cast<float>(region.x0) * cell, static_cast<float>(region.z0) * cell,
                            static_cast<float>(region.x1) * cell, static_cast<float>(region.z1) * cell, region.height);
                        continue;
                    }
                    for (int32_t z = region.z0; z < region.z1; ++z)
                        for (int32_t x = region.x0; x < region.x1; ++x)
                            add(region, static_cast<float>(x) * cell, static_cast<float>(z) * cell, static_cast<float>(x + 1) * cell,
                                static_cast<float>(z + 1) * cell, heightAt(x, z));
                }
            }
}

} // namespace eng
