#include <engine/terrain/data.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

namespace eng {
namespace {

constexpr size_t kMaxChanges = 64;

uint64_t nextRevision() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

} // namespace

GridRect join(const GridRect& a, const GridRect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {std::min(a.x0, b.x0), std::min(a.z0, b.z0), std::max(a.x1, b.x1), std::max(a.z1, b.z1)};
}

TerrainData::TerrainData(uint32_t side, float cell) : side_(side), cell_(cell) {
    if (side < kMinSide || side > kMaxSide || !std::has_single_bit(side))
        throw std::invalid_argument("o lado de um terreno é uma potência de 2, de 64 a 2048 quadrados");
    if (!(cell >= 0.1f && cell <= 100)) throw std::invalid_argument("o quadrado de um terreno tem de 0,1 a 100 de lado");
    const size_t count = size_t{points()} * points();
    heights_.resize(count);
    ground_.resize(count, {255, 0, 0, 0});
    plants_.resize(count);
    for (uint32_t blocks = side / kBlock; blocks > 0; blocks /= 2) ranges_.emplace_back(size_t{blocks} * blocks);
    created_ = revision_ = nextRevision();
}

void TerrainData::changed(const GridRect& area) {
    if (area.empty()) return;
    measure(area);
    revision_ = nextRevision();
    if (changes_.size() == kMaxChanges) {
        created_ = changes_.front().revision; // o que houve até ali não se sabe mais
        changes_.erase(changes_.begin());
    }
    changes_.push_back({revision_, area});
}

std::optional<GridRect> TerrainData::changedSince(uint64_t revision) const {
    if (revision == revision_) return GridRect{};
    if (revision < created_ || revision > revision_) return std::nullopt;
    GridRect all;
    for (const Change& change : changes_)
        if (change.revision > revision) all = join(all, change.area);
    return all;
}

void TerrainData::measure(const GridRect& area) {
    // Um ponto na divisa pertence aos dois blocos.
    uint32_t x0 = (area.x0 > 0 ? area.x0 - 1 : 0) / kBlock, x1 = std::min((area.x1 - 1) / kBlock, side_ / kBlock - 1);
    uint32_t z0 = (area.z0 > 0 ? area.z0 - 1 : 0) / kBlock, z1 = std::min((area.z1 - 1) / kBlock, side_ / kBlock - 1);
    for (uint32_t bz = z0; bz <= z1; ++bz)
        for (uint32_t bx = x0; bx <= x1; ++bx) {
            HeightRange range{std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()};
            for (uint32_t z = bz * kBlock; z <= (bz + 1) * kBlock; ++z)
                for (uint32_t x = bx * kBlock; x <= (bx + 1) * kBlock; ++x) {
                    range.low = std::min(range.low, height(x, z));
                    range.high = std::max(range.high, height(x, z));
                }
            ranges_[0][size_t{bz} * (side_ / kBlock) + bx] = range;
        }
    for (uint32_t level = 1; level < levels(); ++level) {
        x0 /= 2, x1 /= 2, z0 /= 2, z1 /= 2;
        const uint32_t blocks = side_ / kBlock >> level;
        for (uint32_t z = z0; z <= z1; ++z)
            for (uint32_t x = x0; x <= x1; ++x) {
                HeightRange whole = range(level - 1, x * 2, z * 2);
                for (const auto& [dx, dz] : {std::array{1u, 0u}, std::array{0u, 1u}, std::array{1u, 1u}}) {
                    const HeightRange part = range(level - 1, x * 2 + dx, z * 2 + dz);
                    whole = {std::min(whole.low, part.low), std::max(whole.high, part.high)};
                }
                ranges_[level][size_t{z} * blocks + x] = whole;
            }
    }
}

bool TerrainData::contains(float x, float z) const {
    const float half = width() * 0.5f;
    return std::abs(x) <= half && std::abs(z) <= half;
}

TerrainData::Spot TerrainData::spot(float x, float z) const {
    const auto locate = [&](float position, uint32_t& whole, float& rest) {
        const float grid = std::clamp(position / cell_ + static_cast<float>(side_) * 0.5f, 0.0f, static_cast<float>(side_));
        whole = std::min(static_cast<uint32_t>(grid), side_ - 1);
        rest = grid - static_cast<float>(whole);
    };
    Spot result;
    locate(x, result.x, result.u);
    locate(z, result.z, result.v);
    return result;
}

float TerrainData::heightAt(float x, float z) const {
    const auto [ix, iz, u, v] = spot(x, z);
    const float from = height(ix, iz);
    const float to = height(ix + 1, iz + 1);
    if (u >= v) {
        const float corner = height(ix + 1, iz);
        return from + (corner - from) * u + (to - corner) * v;
    }
    const float corner = height(ix, iz + 1);
    return from + (corner - from) * v + (to - corner) * u;
}

Vec3 TerrainData::normal(uint32_t x, uint32_t z) const {
    const uint32_t left = x > 0 ? x - 1 : 0, right = std::min(x + 1, side_);
    const uint32_t near = z > 0 ? z - 1 : 0, far = std::min(z + 1, side_);
    const float slopeX = (height(right, z) - height(left, z)) / (static_cast<float>(right - left) * cell_);
    const float slopeZ = (height(x, far) - height(x, near)) / (static_cast<float>(far - near) * cell_);
    return normalize(Vec3{-slopeX, 1, -slopeZ});
}

Vec3 TerrainData::normalAt(float x, float z) const {
    const auto [ix, iz, u, v] = spot(x, z);
    return normalize(blend(blend(normal(ix, iz), normal(ix + 1, iz), u), blend(normal(ix, iz + 1), normal(ix + 1, iz + 1), u), v));
}

std::array<float, TerrainData::kChannels> TerrainData::mix(const std::vector<Channels>& values, float x, float z) const {
    const auto [ix, iz, u, v] = spot(x, z);
    std::array<float, kChannels> result{};
    for (size_t i = 0; i < kChannels; ++i) {
        const auto value = [&](uint32_t dx, uint32_t dz) { return static_cast<float>(values[at(ix + dx, iz + dz)][i]); };
        result[i] = std::lerp(std::lerp(value(0, 0), value(1, 0), u), std::lerp(value(0, 1), value(1, 1), u), v) / 255;
    }
    return result;
}

std::array<float, TerrainData::kChannels> TerrainData::groundAt(float x, float z) const { return mix(ground_, x, z); }
std::array<float, TerrainData::kChannels> TerrainData::plantsAt(float x, float z) const { return mix(plants_, x, z); }

Vec3 TerrainData::place(uint32_t x, uint32_t z) const {
    const float half = static_cast<float>(side_) * 0.5f;
    return {(static_cast<float>(x) - half) * cell_, height(x, z), (static_cast<float>(z) - half) * cell_};
}

std::optional<float> TerrainData::raycast(Vec3 from, Vec3 path) const {
    // Só interessa o trecho dentro da caixa do terreno.
    const HeightRange all = range(levels() - 1, 0, 0);
    const float half = width() * 0.5f;
    float enter = 0, leave = 1;
    const auto limit = [&](float start, float along, float low, float high) {
        if (std::abs(along) < 1e-12f) return start >= low && start <= high;
        const float a = (low - start) / along, b = (high - start) / along;
        enter = std::max(enter, std::min(a, b));
        leave = std::min(leave, std::max(a, b));
        return enter <= leave;
    };
    if (!limit(from.x, path.x, -half, half) || !limit(from.z, path.z, -half, half) ||
        !limit(from.y, path.y, all.low - 0.01f, all.high + 0.01f))
        return std::nullopt;

    // De quadrado em quadrado, na ordem em que o raio passa.
    const Vec3 start = from + path * enter;
    const Spot first = spot(start.x, start.z);
    int x = static_cast<int>(first.x), z = static_cast<int>(first.z);
    const auto edge = [&](int line) { return (static_cast<float>(line) - static_cast<float>(side_) * 0.5f) * cell_; };
    const float never = std::numeric_limits<float>::max();
    const auto hit = [&](Vec3 a, Vec3 b, Vec3 c) -> std::optional<float> {
        const Vec3 up = cross(b - a, c - a);
        const float falling = dot(path, up);
        if (falling >= 0) return std::nullopt; // por baixo ou de lado
        const float t = dot(a - from, up) / falling;
        if (t < 0 || t > 1) return std::nullopt;
        const Vec3 point = from + path * t;
        constexpr float kSlack = -1e-4f; // para não passar pela emenda
        const float size = dot(up, up);
        if (dot(cross(b - a, point - a), up) < kSlack * size || dot(cross(c - b, point - b), up) < kSlack * size ||
            dot(cross(a - c, point - c), up) < kSlack * size)
            return std::nullopt;
        return t;
    };
    while (x >= 0 && z >= 0 && x < static_cast<int>(side_) && z < static_cast<int>(side_)) {
        const auto px = static_cast<uint32_t>(x), pz = static_cast<uint32_t>(z);
        const Vec3 a = place(px, pz), b = place(px, pz + 1), c = place(px + 1, pz + 1), d = place(px + 1, pz);
        const auto one = hit(a, b, c), other = hit(a, c, d);
        if (one && other) return std::min(*one, *other);
        if (one) return one;
        if (other) return other;
        const float nextX = path.x > 0 ? (edge(x + 1) - from.x) / path.x : path.x < 0 ? (edge(x) - from.x) / path.x : never;
        const float nextZ = path.z > 0 ? (edge(z + 1) - from.z) / path.z : path.z < 0 ? (edge(z) - from.z) / path.z : never;
        if (std::min(nextX, nextZ) > leave) break;
        if (nextX <= nextZ) x += path.x > 0 ? 1 : -1;
        else z += path.z > 0 ? 1 : -1;
    }
    return std::nullopt;
}

} // namespace eng
