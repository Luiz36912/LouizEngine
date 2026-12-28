#include <engine/terrain/generate.h>

#include "hash.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eng {
namespace {

float smooth(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
float step(float low, float high, float value) {
    const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

} // namespace

float noise(float x, float z, uint32_t seed) {
    const float fx = std::floor(x), fz = std::floor(z);
    const auto ix = static_cast<int32_t>(fx), iz = static_cast<int32_t>(fz);
    const auto slope = [&](int32_t dx, int32_t dz) {
        const float angle = unitHash(static_cast<uint32_t>(ix + dx), static_cast<uint32_t>(iz + dz), seed) * 2 * std::numbers::pi_v<float>;
        return std::cos(angle) * (x - fx - static_cast<float>(dx)) + std::sin(angle) * (z - fz - static_cast<float>(dz));
    };
    const float u = smooth(x - fx), v = smooth(z - fz);
    return std::lerp(std::lerp(slope(0, 0), slope(1, 0), u), std::lerp(slope(0, 1), slope(1, 1), u), v) * std::numbers::sqrt2_v<float>;
}

float layeredNoise(float x, float z, uint32_t seed) {
    float sum = 0, weight = 0, amount = 1;
    for (uint32_t layer = 0; layer < 5; ++layer) {
        sum += noise(x, z, seed + layer * 101) * amount;
        weight += amount;
        amount *= 0.45f;
        x *= 2.03f, z *= 2.03f;
    }
    return sum / weight;
}

void raiseHills(TerrainData& terrain, const HillOptions& options) {
    const float size = std::max(options.size, 1.0f);
    for (uint32_t z = 0; z < terrain.points(); ++z)
        for (uint32_t x = 0; x < terrain.points(); ++x) {
            const Vec3 at = terrain.place(x, z);
            const float open = step(options.clearing, options.clearing + size * 0.5f, std::hypot(at.x, at.z));
            const float hills = std::clamp(layeredNoise(at.x / size, at.z / size, options.seed) * 0.9f + 0.4f, 0.0f, 1.2f);
            terrain.height(x, z) = hills * options.height * open;
        }
    for (uint32_t z = 0; z < terrain.points(); ++z)
        for (uint32_t x = 0; x < terrain.points(); ++x) {
            const Vec3 at = terrain.place(x, z);
            const float level = step(0.8f, 0.92f, terrain.normal(x, z).y);
            const float earth = step(0.15f, 0.4f, layeredNoise(at.x / size * 2 + 50, at.z / size * 2, options.seed + 7));
            const float woods = step(0.02f, 0.2f, layeredNoise(at.x / size, at.z / size + 90, options.seed + 13)) *
                                step(options.clearing * 1.2f, options.clearing * 1.2f + 10, std::hypot(at.x, at.z));
            const auto painted = static_cast<uint8_t>(std::lround(earth * 255));
            terrain.ground(x, z) = {static_cast<uint8_t>(255 - painted), painted, 0, 0};
            terrain.plants(x, z) = {static_cast<uint8_t>(std::lround(level * (1 - earth) * 255)),
                                    static_cast<uint8_t>(std::lround(level * woods * 255)), 0, 0};
        }
    terrain.changed(terrain.whole());
}

} // namespace eng
