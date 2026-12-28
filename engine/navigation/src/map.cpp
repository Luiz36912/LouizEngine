#include <engine/navigation/map.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace eng {
namespace {

constexpr float kFar = 1e5f;
constexpr float kTouch = 0.05f;       // alturas mais próximas que isto são a mesma
constexpr size_t kMaxTiles = 4096;    // dezenas de KB cada um
constexpr uint32_t kNone = UINT32_MAX;
constexpr std::array<std::array<int, 2>, 8> kAround{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};

uint64_t keyOf(int32_t x, int32_t z) { return uint64_t{static_cast<uint32_t>(x)} << 32 | static_cast<uint32_t>(z); }

int32_t tileOf(int32_t cell) { return cell >= 0 ? cell / WalkMap::kTile : -((-cell + WalkMap::kTile - 1) / WalkMap::kTile); }

// Polígono convexo pequeno; cortar um triângulo por 4 lados dá no máximo 7 pontos.
struct Polygon {
    std::array<Vec3, 8> points;
    int count = 0;
};

// Fica com a parte em que axis (0 = x, 2 = z) * sign >= limit * sign.
Polygon cut(const Polygon& from, bool x, float limit, float sign) {
    Polygon result;
    const auto side = [&](Vec3 p) { return ((x ? p.x : p.z) - limit) * sign; };
    for (int i = 0; i < from.count; ++i) {
        const Vec3 a = from.points[static_cast<size_t>(i)];
        const Vec3 b = from.points[static_cast<size_t>((i + 1) % from.count)];
        const float da = side(a), db = side(b);
        if (da >= 0 && result.count < 8) result.points[static_cast<size_t>(result.count++)] = a;
        if ((da >= 0) != (db >= 0) && result.count < 8)
            result.points[static_cast<size_t>(result.count++)] = blend(a, b, da / (da - db));
    }
    return result;
}

} // namespace

WalkMap::WalkMap(const WalkerSize& size, Source source) : size_(size), source_(std::move(source)) {
    size_.radius = std::clamp(size_.radius, 0.05f, 10.0f);
    // Duas células por raio: basta tirar as que encostam em algo para sobrar espaço para o corpo.
    cell_ = std::clamp(size_.radius * 0.5f, 0.1f, 0.5f);
    margin_ = std::max(static_cast<int>(std::lround(size_.radius / cell_)) - 1, 1) + 1;
}

int32_t WalkMap::cellAt(float position) const { return static_cast<int32_t>(std::floor(position / cell_)); }

void WalkMap::changed(const Box& area) {
    if (tiles_.empty()) return;
    const auto limit = [](float v) { return std::clamp(v, -kFar, kFar); };
    const int32_t x0 = tileOf(cellAt(limit(area.min.x)) - margin_), x1 = tileOf(cellAt(limit(area.max.x)) + margin_);
    const int32_t z0 = tileOf(cellAt(limit(area.min.z)) - margin_), z1 = tileOf(cellAt(limit(area.max.z)) + margin_);
    if ((int64_t{x1} - x0 + 1) * (int64_t{z1} - z0 + 1) > static_cast<int64_t>(tiles_.size())) {
        std::erase_if(tiles_, [&](const auto& entry) {
            const auto x = static_cast<int32_t>(entry.first >> 32), z = static_cast<int32_t>(entry.first);
            return x >= x0 && x <= x1 && z >= z0 && z <= z1;
        });
        return;
    }
    for (int32_t x = x0; x <= x1; ++x)
        for (int32_t z = z0; z <= z1; ++z) tiles_.erase(keyOf(x, z));
}

const WalkMap::Tile& WalkMap::tile(int32_t x, int32_t z) {
    auto& entry = tiles_[keyOf(x, z)];
    if (!entry) {
        entry = std::make_unique<Tile>();
        build(*entry, x, z);
        ++built_;
    }
    return *entry;
}

std::span<const WalkMap::Floor> WalkMap::column(int32_t x, int32_t z) {
    const int32_t tileX = tileOf(x), tileZ = tileOf(z);
    const Tile& in = tile(tileX, tileZ);
    const auto index = static_cast<size_t>((z - tileZ * kTile) * kTile + x - tileX * kTile);
    return std::span(in.floors).subspan(in.first[index], in.first[index + 1] - in.first[index]);
}

const WalkMap::Floor* WalkMap::neighbour(const Floor& from, int32_t x, int32_t z) {
    for (const Floor& floor : column(x, z))
        if (std::abs(floor.height - from.height) <= size_.step &&
            std::min(floor.ceiling, from.ceiling) - std::max(floor.height, from.height) >= size_.height)
            return &floor;
    return nullptr;
}

Place WalkMap::placeOf(const Cell& cell) const { return {tileOf(cell.x), tileOf(cell.z), cell.floor->region}; }

Vec3 WalkMap::center(const Cell& cell) const {
    return {(static_cast<float>(cell.x) + 0.5f) * cell_, cell.floor->height, (static_cast<float>(cell.z) + 0.5f) * cell_};
}

std::optional<WalkMap::Cell> WalkMap::locate(Vec3 point) {
    if (!(std::abs(point.x) < kFar && std::abs(point.y) < kFar && std::abs(point.z) < kFar)) return std::nullopt;
    if (tiles_.size() > kMaxTiles) tiles_.clear();
    const int32_t x = cellAt(point.x), z = cellAt(point.z);
    const int reach = static_cast<int>(std::ceil(std::max(size_.radius * 4, 1.0f) / cell_));
    std::optional<Cell> best;
    float bestScore = std::numeric_limits<float>::max();
    for (int ring = 0; ring <= reach; ++ring) {
        const float near = std::max(static_cast<float>(ring) - 1, 0.0f) * cell_;
        if (best && near * near > bestScore) break;
        for (int dz = -ring; dz <= ring; ++dz)
            for (int dx = -ring; dx <= ring; dx += std::abs(dz) == ring ? 1 : std::max(ring * 2, 1)) {
                for (const Floor& floor : column(x + dx, z + dz)) {
                    const float above = floor.height - point.y;
                    if (above > size_.height || above < -8) continue;
                    // Um chão acima do ponto é pior: o ponto costuma ser dado pelos pés, ou mais alto.
                    const float vertical = above > 0 ? above * 2 : above * 0.5f;
                    const Cell cell{x + dx, z + dz, &floor};
                    const Vec3 middle = center(cell);
                    const float away = std::max(std::hypot(middle.x - point.x, middle.z - point.z) - cell_ * 0.71f, 0.0f);
                    const float score = away * away + vertical * vertical;
                    if (score >= bestScore) continue;
                    bestScore = score;
                    best = cell;
                }
            }
    }
    return best;
}

bool WalkMap::straight(Vec3 from, Vec3 to) {
    const auto start = locate(from);
    if (!start || start->x != cellAt(from.x) || start->z != cellAt(from.z)) return false;
    // De célula em célula, pela que a linha cruza primeiro.
    int32_t x = start->x, z = start->z;
    const int32_t endX = cellAt(to.x), endZ = cellAt(to.z);
    const Floor* floor = start->floor;
    const float dx = to.x - from.x, dz = to.z - from.z;
    const int stepX = dx > 0 ? 1 : -1, stepZ = dz > 0 ? 1 : -1;
    const auto next = [&](int32_t cell, int step, float begin, float path) {
        if (std::abs(path) < 1e-9f) return std::numeric_limits<float>::max();
        return (static_cast<float>(cell + (step > 0 ? 1 : 0)) * cell_ - begin) / path;
    };
    for (int left = std::abs(endX - x) + std::abs(endZ - z); left > 0; --left) {
        const bool alongX = x == endX ? false : z == endZ ? true : next(x, stepX, from.x, dx) < next(z, stepZ, from.z, dz);
        (alongX ? x : z) += alongX ? stepX : stepZ;
        floor = neighbour(*floor, x, z);
        if (!floor) return false;
    }
    return std::abs(floor->height - to.y) < size_.height;
}

// ---- cálculo de um ladrilho

void WalkMap::addSolids(const Obstacles& found, Vec3 origin, int side) {
    const float limit = std::cos(radians(size_.slope));
    std::vector<Column> own; // de um sólido cheio, por célula
    for (const Obstacles::Piece& piece : found.pieces) {
        const auto points = std::span(found.points).subspan(piece.first, piece.count);
        int left = side, right = -1, near = side, far = -1; // células que o sólido toca
        if (piece.solid) {
            const auto [minX, maxX] = std::ranges::minmax(points, {}, &Vec3::x);
            const auto [minZ, maxZ] = std::ranges::minmax(points, {}, &Vec3::z);
            const auto at = [&](float v, float zero) {
                return static_cast<int>(std::clamp(std::floor((v - zero) / cell_), -1.0f, static_cast<float>(side)));
            };
            left = std::max(at(minX.x, origin.x), 0), right = std::min(at(maxX.x, origin.x), side - 1);
            near = std::max(at(minZ.z, origin.z), 0), far = std::min(at(maxZ.z, origin.z), side - 1);
            if (left > right || near > far) continue;
            own.assign(static_cast<size_t>((right - left + 1) * (far - near + 1)), {kNone, 0, 0, 0, false});
        }
        const auto add = [&](int x, int z, float bottom, float top, float middle, bool flat) {
            const auto cell = static_cast<uint32_t>(z * side + x);
            if (!piece.solid) return void(solids_.push_back({cell, bottom, top, middle, flat}));
            Column& column = own[static_cast<size_t>((z - near) * (right - left + 1) + x - left)];
            if (column.cell == kNone) {
                column = {cell, bottom, top, middle, flat};
                return;
            }
            column.bottom = std::min(column.bottom, bottom);
            column.top = std::max(column.top, top);
            if (middle > column.floor + kTouch) column.flat = flat;
            else if (middle > column.floor - kTouch) column.flat |= flat;
            column.floor = std::max(column.floor, middle);
        };
        for (size_t i = 0; i + 2 < points.size(); i += 3) {
            const std::array corners{points[i] - origin, points[i + 1] - origin, points[i + 2] - origin};
            const Vec3 normal = cross(corners[1] - corners[0], corners[2] - corners[0]);
            const float size = length(normal);
            if (size < 1e-9f) continue;
            const bool flat = std::abs(normal.y) >= limit * size;
            const bool steep = std::abs(normal.y) < 0.01f * size;
            const auto heightAt = [&](float x, float z) {
                return corners[0].y - (normal.x * (x - corners[0].x) + normal.z * (z - corners[0].z)) / normal.y;
            };
            const auto [low, high] = std::minmax({corners[0].z, corners[1].z, corners[2].z});
            const float edge = static_cast<float>(side) * cell_;
            if (high < 0 || low > edge) continue;
            const Polygon whole{{corners[0], corners[1], corners[2]}, 3};
            const int firstRow = std::clamp(static_cast<int>(std::max(low, 0.0f) / cell_), 0, side - 1);
            const int lastRow = std::clamp(static_cast<int>(std::min(high, edge) / cell_), 0, side - 1);
            for (int z = firstRow; z <= lastRow; ++z) {
                const float z0 = static_cast<float>(z) * cell_, z1 = z0 + cell_;
                const Polygon row = cut(cut(whole, false, z0, 1), false, z1, -1);
                if (row.count == 0) continue;
                const auto inRow = std::span(row.points).first(static_cast<size_t>(row.count));
                const auto [minX, maxX] = std::ranges::minmax(inRow, {}, &Vec3::x);
                if (maxX.x < 0 || minX.x > edge) continue;
                // No meio, o triângulo cobre a célula inteira: a altura sai direto do plano.
                float fullFrom = 1, fullTo = 0;
                if (!steep) {
                    float from0 = kFar, to0 = -kFar, from1 = kFar, to1 = -kFar; // largura nas duas bordas da fileira
                    for (const Vec3 p : inRow) {
                        if (p.z <= z0 + 1e-5f) from0 = std::min(from0, p.x), to0 = std::max(to0, p.x);
                        if (p.z >= z1 - 1e-5f) from1 = std::min(from1, p.x), to1 = std::max(to1, p.x);
                    }
                    fullFrom = std::max(from0, from1), fullTo = std::min(to0, to1);
                }
                const int firstCell = std::clamp(static_cast<int>(std::max(minX.x, 0.0f) / cell_), 0, side - 1);
                const int lastCell = std::clamp(static_cast<int>(std::min(maxX.x, edge) / cell_), 0, side - 1);
                const float slopeX = steep ? 0 : std::abs(normal.x / normal.y), slopeZ = steep ? 0 : std::abs(normal.z / normal.y);
                const float spread = (slopeX + slopeZ) * cell_ * 0.5f;
                for (int x = firstCell; x <= lastCell; ++x) {
                    const float x0 = static_cast<float>(x) * cell_, x1 = x0 + cell_;
                    if (x0 >= fullFrom && x1 <= fullTo) {
                        const float middle = heightAt(x0 + cell_ * 0.5f, z0 + cell_ * 0.5f);
                        add(x, z, middle - spread, middle + spread, middle, flat);
                        continue;
                    }
                    const Polygon part = cut(cut(row, true, x0, 1), true, x1, -1);
                    if (part.count == 0) continue;
                    const auto [bottom, top] =
                        std::ranges::minmax(std::span(part.points).first(static_cast<size_t>(part.count)), {}, &Vec3::y);
                    const float middle =
                        steep ? top.y : std::clamp(heightAt(x0 + cell_ * 0.5f, z0 + cell_ * 0.5f), bottom.y, top.y);
                    add(x, z, bottom.y, top.y, middle, flat);
                }
            }
        }
        for (const Column& column : own)
            if (column.cell != kNone) solids_.push_back(column);
        own.clear();
    }
}

void WalkMap::build(Tile& result, int32_t tileX, int32_t tileZ) {
    const int side = kTile + margin_ * 2;
    const Vec3 origin{static_cast<float>(tileX * kTile - margin_) * cell_, 0, static_cast<float>(tileZ * kTile - margin_) * cell_};
    const float width = static_cast<float>(side) * cell_;
    Obstacles found;
    source_({{origin.x, -kFar, origin.z}, {origin.x + width, kFar, origin.z + width}}, found);
    solids_.clear();
    addSolids(found, origin, side);

    std::ranges::sort(solids_, [](const Column& a, const Column& b) {
        return a.cell != b.cell ? a.cell < b.cell : a.bottom != b.bottom ? a.bottom < b.bottom : a.top < b.top;
    });

    // Juntos, os sólidos de cada célula deixam vãos; os que cabem uma pessoa têm chão.
    struct Gap {
        float height = 0;
        float ceiling = 0;
        bool open = true;
    };
    const auto cells = static_cast<size_t>(side) * static_cast<size_t>(side);
    std::vector<uint32_t> firstGap(cells + 1);
    std::vector<Gap> gaps;
    for (size_t cell = 0, i = 0; cell < cells; ++cell) {
        firstGap[cell] = static_cast<uint32_t>(gaps.size());
        while (i < solids_.size() && solids_[i].cell == cell) {
            Column whole = solids_[i++];
            while (i < solids_.size() && solids_[i].cell == cell && solids_[i].bottom <= whole.top + kTouch) {
                const Column& next = solids_[i++];
                if (next.floor > whole.floor + kTouch) whole.flat = next.flat;
                else if (next.floor > whole.floor - kTouch) whole.flat |= next.flat;
                whole.floor = std::max(whole.floor, next.floor);
                whole.top = std::max(whole.top, next.top);
            }
            const float ceiling = i < solids_.size() && solids_[i].cell == cell ? solids_[i].bottom : kFar * 2;
            if (whole.flat && ceiling - whole.floor >= size_.height) gaps.push_back({whole.floor, ceiling, true});
        }
    }
    firstGap[cells] = static_cast<uint32_t>(gaps.size());

    // Tira o que fica encostado em paredes e em beiradas.
    const auto beside = [&](const Gap& from, size_t cell) -> Gap* {
        for (uint32_t i = firstGap[cell]; i < firstGap[cell + 1]; ++i)
            if (std::abs(gaps[i].height - from.height) <= size_.step &&
                std::min(gaps[i].ceiling, from.ceiling) - std::max(gaps[i].height, from.height) >= size_.height)
                return &gaps[i];
        return nullptr;
    };
    std::vector<uint32_t> closed;
    const int passes = margin_ - 1;
    for (int pass = 0; pass < passes; ++pass) {
        closed.clear();
        for (int z = 0; z < side; ++z)
            for (int x = 0; x < side; ++x) {
                const auto cell = static_cast<size_t>(z * side + x);
                for (uint32_t i = firstGap[cell]; i < firstGap[cell + 1]; ++i) {
                    if (!gaps[i].open) continue;
                    for (const auto& [dx, dz] : kAround) {
                        if (x + dx < 0 || x + dx >= side || z + dz < 0 || z + dz >= side) continue; // só na margem
                        const Gap* next = beside(gaps[i], static_cast<size_t>((z + dz) * side + x + dx));
                        if (next && next->open) continue;
                        closed.push_back(i);
                        break;
                    }
                }
            }
        for (const uint32_t i : closed) gaps[i].open = false;
    }

    result.first.assign(size_t{kTile} * kTile + 1, 0);
    for (int z = 0; z < kTile; ++z)
        for (int x = 0; x < kTile; ++x) {
            const auto cell = static_cast<size_t>((z + margin_) * side + x + margin_);
            result.first[static_cast<size_t>(z * kTile + x)] = static_cast<uint32_t>(result.floors.size());
            for (uint32_t i = firstGap[cell]; i < firstGap[cell + 1]; ++i)
                if (gaps[i].open) result.floors.push_back({gaps[i].height, gaps[i].ceiling, kNone});
        }
    result.first.back() = static_cast<uint32_t>(result.floors.size());
    group(result, tileX, tileZ);
}

// Junta as células em retângulos em que dá para andar em qualquer direção.
void WalkMap::group(Tile& tile, int32_t tileX, int32_t tileZ) const {
    const auto find = [&](const Floor& from, int x, int z) -> Floor* {
        if (x >= kTile || z >= kTile) return nullptr;
        const auto index = static_cast<size_t>(z * kTile + x);
        for (uint32_t i = tile.first[index]; i < tile.first[index + 1]; ++i) {
            Floor& floor = tile.floors[i];
            if (std::abs(floor.height - from.height) <= size_.step &&
                std::min(floor.ceiling, from.ceiling) - std::max(floor.height, from.height) >= size_.height)
                return &floor;
        }
        return nullptr;
    };
    std::array<Floor*, size_t{kRegion} * kRegion> inside{};
    for (int z = 0; z < kTile; ++z)
        for (int x = 0; x < kTile; ++x) {
            const auto index = static_cast<size_t>(z * kTile + x);
            for (uint32_t i = tile.first[index]; i < tile.first[index + 1]; ++i) {
                if (tile.floors[i].region != kNone) continue;
                int width = 1, depth = 1;
                inside[0] = &tile.floors[i];
                // Alinhados a cada kRegion células, para formar uma grade regular em lugares abertos.
                const int maxWidth = kRegion - x % kRegion, maxDepth = kRegion - z % kRegion;
                while (width < maxWidth) {
                    Floor* next = find(*inside[static_cast<size_t>(width - 1)], x + width, z);
                    if (!next || next->region != kNone) break;
                    inside[static_cast<size_t>(width++)] = next;
                }
                while (depth < maxDepth) {
                    bool whole = true;
                    for (int c = 0; c < width && whole; ++c) {
                        Floor* next = find(*inside[static_cast<size_t>((depth - 1) * width + c)], x + c, z + depth);
                        whole = next && next->region == kNone &&
                                (c == 0 || find(*inside[static_cast<size_t>(depth * width + c - 1)], x + c, z + depth) == next);
                        inside[static_cast<size_t>(depth * width + c)] = next;
                    }
                    if (!whole) break;
                    ++depth;
                }
                const auto region = static_cast<uint32_t>(tile.regions.size());
                const float height = inside[0]->height;
                for (int c = 0; c < width * depth; ++c) inside[static_cast<size_t>(c)]->region = region;
                const int32_t x0 = tileX * kTile + x, z0 = tileZ * kTile + z;
                tile.regions.push_back({x0, z0, x0 + width, z0 + depth, height});
            }
        }
}

} // namespace eng
