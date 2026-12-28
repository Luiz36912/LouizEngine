#include <engine/terrain/scatter.h>

#include "hash.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eng {
namespace {

constexpr float kMostCells = 1024; // por lado

} // namespace

float scatterSpacing(const TerrainData& terrain, const ScatterRule& rule) {
    const float wanted = std::isfinite(rule.spacing) ? rule.spacing : 1;
    return std::max({wanted, 0.25f, terrain.width() / kMostCells});
}

uint32_t scatterSide(const TerrainData& terrain, const ScatterRule& rule) {
    return static_cast<uint32_t>(std::ceil(terrain.width() / scatterSpacing(terrain, rule) - 1e-3f));
}

void scatter(const TerrainData& terrain, const ScatterRule& rule, const GridRect& cells, std::vector<PlantSpot>& spots) {
    if (rule.channel >= TerrainData::kChannels) return;
    const float spacing = scatterSpacing(terrain, rule);
    const float half = terrain.width() * 0.5f;
    const float steepest = std::cos(radians(std::clamp(rule.maxSlope, 0.0f, 90.0f)));
    const uint32_t side = scatterSide(terrain, rule);
    for (uint32_t z = cells.z0; z < std::min(cells.z1, side); ++z)
        for (uint32_t x = cells.x0; x < std::min(cells.x1, side); ++x) {
            const auto draw = [&](uint32_t what) { return unitHash(x, z, rule.seed * 8 + what); };
            const float px = (static_cast<float>(x) + 0.15f + 0.7f * draw(0)) * spacing - half;
            const float pz = (static_cast<float>(z) + 0.15f + 0.7f * draw(1)) * spacing - half;
            if (!terrain.contains(px, pz)) continue;
            const float amount = terrain.plantsAt(px, pz)[rule.channel];
            if (draw(2) >= amount || terrain.normalAt(px, pz).y < steepest) continue;
            const float size = std::lerp(rule.minSize, rule.maxSize, draw(3));
            if (!(size > 0.001f)) continue;
            spots.push_back({{px, terrain.heightAt(px, pz) - rule.sink, pz}, draw(4) * 2 * std::numbers::pi_v<float>, size});
        }
}

} // namespace eng
