#include <engine/terrain/lod.h>

#include <algorithm>
#include <cmath>

namespace eng {
namespace {

struct Selection {
    const TerrainData& terrain;
    Vec3 eye;
    float detail;
    std::vector<TerrainPatch>& patches;

    // Distância de eye à caixa de um bloco.
    float away(uint32_t level, uint32_t x, uint32_t z) const {
        const HeightRange range = terrain.range(level, x, z);
        const float size = static_cast<float>(TerrainData::kBlock << level) * terrain.cell();
        const float half = terrain.width() * 0.5f;
        const float left = static_cast<float>(x) * size - half, near = static_cast<float>(z) * size - half;
        const auto outside = [](float v, float low, float high) { return std::max({low - v, v - high, 0.0f}); };
        return std::hypot(outside(eye.x, left, left + size), outside(eye.y, range.low, range.high), outside(eye.z, near, near + size));
    }
    void add(uint32_t level, uint32_t x, uint32_t z) const {
        const uint32_t size = TerrainData::kBlock << level;
        patches.push_back({x * size, z * size, level, terrain.range(level, x, z)});
    }
    // Um bloco do nível level + 1, desenhado em quatro partes do nível level ou de outros mais detalhados.
    void visit(uint32_t level, uint32_t x, uint32_t z) const {
        const float finer = level > 0 ? detail * static_cast<float>(1u << (level - 1)) : 0;
        const bool split = level > 0 && away(level + 1, x, z) < finer;
        for (uint32_t part = 0; part < 4; ++part) {
            const uint32_t px = x * 2 + (part & 1), pz = z * 2 + (part >> 1);
            if (split && away(level, px, pz) < finer) visit(level - 1, px, pz);
            else add(level, px, pz);
        }
    }
};

} // namespace

void selectPatches(const TerrainData& terrain, Vec3 eye, float detail, std::vector<TerrainPatch>& patches) {
    patches.clear();
    const float least = 96 * terrain.cell();
    Selection{terrain, eye, std::max(detail, least), patches}.visit(terrain.levels() - 2, 0, 0);
}

} // namespace eng
