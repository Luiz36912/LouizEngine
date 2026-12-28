#include <engine/terrain/brush.h>
#include <engine/terrain/generate.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eng {
namespace {

constexpr float kClimb = 1.5f; // raios por segundo que o pincel ergue, com toda a força
constexpr float kPaint = 6;    // vezes por segundo que pinta tudo

using Channels = TerrainData::Channels;

// Chega a target aos poucos, mas sempre anda: um passo pequeno não pode ser arredondado para nada.
uint8_t toward(uint8_t value, float target, float amount) {
    const float change = (target - static_cast<float>(value)) * std::min(amount, 1.0f);
    if (std::abs(target - static_cast<float>(value)) < 0.5f) return value;
    const float step = std::abs(change) < 1 ? std::copysign(1.0f, change) : change;
    return static_cast<uint8_t>(std::clamp(std::lround(static_cast<float>(value) + step), 0l, 255l));
}

void paintGround(Channels& ground, size_t channel, float amount) {
    const uint8_t before = ground[channel];
    const uint8_t after = toward(before, 255, amount);
    if (after == before) return;
    ground[channel] = after;
    // Os outros dividem o que sobrou na mesma proporção; a sobra do arredondamento fica com o maior.
    const int rest = 255 - after, old = 255 - before;
    int sum = 0;
    size_t largest = channel == 0 ? 1 : 0;
    for (size_t i = 0; i < ground.size(); ++i) {
        if (i == channel) continue;
        ground[i] = static_cast<uint8_t>(ground[i] * rest / old);
        sum += ground[i];
        if (ground[i] > ground[largest]) largest = i;
    }
    ground[largest] = static_cast<uint8_t>(ground[largest] + rest - sum);
}

} // namespace

GridRect paint(TerrainData& terrain, const Brush& brush, float x, float z, float seconds) {
    const float radius = std::max(brush.radius, terrain.cell());
    const float half = static_cast<float>(terrain.side()) * 0.5f;
    const auto first = [&](float v) { return static_cast<uint32_t>(std::clamp(std::ceil((v - radius) / terrain.cell() + half), 0.0f, half * 2 + 1)); };
    const auto last = [&](float v) { return static_cast<uint32_t>(std::clamp(std::floor((v + radius) / terrain.cell() + half) + 1, 0.0f, half * 2 + 1)); };
    const GridRect area{first(x), first(z), last(x), last(z)};
    if (area.empty() || !(brush.strength > 0) || !(seconds > 0)) return {};

    std::vector<float> smoothed; // calculado antes de mudar os vizinhos
    if (brush.kind == BrushKind::Smooth) {
        smoothed.reserve(area.count());
        for (uint32_t pz = area.z0; pz < area.z1; ++pz)
            for (uint32_t px = area.x0; px < area.x1; ++px) {
                float sum = 0;
                float count = 0;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = static_cast<int>(px) + dx, nz = static_cast<int>(pz) + dz;
                        if (nx < 0 || nz < 0 || nx > static_cast<int>(terrain.side()) || nz > static_cast<int>(terrain.side())) continue;
                        sum += terrain.height(static_cast<uint32_t>(nx), static_cast<uint32_t>(nz));
                        ++count;
                    }
                smoothed.push_back(sum / count);
            }
    }
    const float sign = brush.reverse ? -1.0f : 1.0f;
    for (uint32_t pz = area.z0; pz < area.z1; ++pz)
        for (uint32_t px = area.x0; px < area.x1; ++px) {
            const Vec3 at = terrain.place(px, pz);
            const float away = std::hypot(at.x - x, at.z - z) / radius;
            if (away >= 1) continue;
            const float edge = 1 - away * away * (3 - 2 * away); // some aos poucos na beirada
            const float force = brush.strength * edge * seconds;
            float& height = terrain.height(px, pz);
            switch (brush.kind) {
            case BrushKind::Raise: height += sign * force * kClimb * radius; break;
            case BrushKind::Flatten: height += (brush.level - height) * std::min(force * 8, 1.0f); break;
            case BrushKind::Smooth: {
                const size_t index = size_t{pz - area.z0} * area.width() + px - area.x0;
                height += (smoothed[index] - height) * std::min(force * 40, 1.0f);
                break;
            }
            case BrushKind::Roughen: {
                const float size = std::max(radius * 0.35f, terrain.cell() * 3);
                height += sign * layeredNoise(at.x / size, at.z / size, 5) * force * radius;
                break;
            }
            case BrushKind::Ground: paintGround(terrain.ground(px, pz), std::min(brush.channel, 3u), force * kPaint); break;
            case BrushKind::Plant: {
                // Aqui a força é a quantidade a que se chega, e não a pressa.
                uint8_t& amount = terrain.plants(px, pz)[std::min(brush.channel, 3u)];
                const float target = brush.reverse ? 0 : brush.strength * 255;
                if (brush.reverse || static_cast<float>(amount) < target) amount = toward(amount, target, edge * seconds * kPaint);
                break;
            }
            }
        }
    terrain.changed(area);
    return area;
}

TerrainPiece copyPiece(const TerrainData& terrain, const GridRect& area) {
    TerrainPiece piece{area, {}, {}, {}};
    piece.heights.reserve(area.count());
    piece.ground.reserve(area.count());
    piece.plants.reserve(area.count());
    for (uint32_t z = area.z0; z < area.z1; ++z)
        for (uint32_t x = area.x0; x < area.x1; ++x) {
            piece.heights.push_back(terrain.height(x, z));
            piece.ground.push_back(terrain.ground(x, z));
            piece.plants.push_back(terrain.plants(x, z));
        }
    return piece;
}

void pastePiece(TerrainData& terrain, const TerrainPiece& piece) {
    size_t i = 0;
    for (uint32_t z = piece.area.z0; z < piece.area.z1; ++z)
        for (uint32_t x = piece.area.x0; x < piece.area.x1; ++x, ++i) {
            terrain.height(x, z) = piece.heights[i];
            terrain.ground(x, z) = piece.ground[i];
            terrain.plants(x, z) = piece.plants[i];
        }
    terrain.changed(piece.area);
}

} // namespace eng
