#include <engine/navigation/search.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kMaxVisits = 20'000;
constexpr uint32_t kIsland = 48;    // regiões; um lugar separado maior que isto não é percebido antes da busca
constexpr uint32_t kPatience = 200; // visitas sem melhorar, quando já se sabe que não dá para chegar

// > 0 se c fica à direita de quem vai de a para b, visto de cima.
float turn(Vec3 a, Vec3 b, Vec3 c) { return (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z); }
bool same(Vec3 a, Vec3 b) { return std::abs(a.x - b.x) + std::abs(a.z - b.z) < 1e-4f; }

// Onde quem vai de from para to cruza a passagem, que é paralela a um dos eixos.
Vec3 crossing(Vec3 from, Vec3 to, Vec3 left, Vec3 right) {
    const bool alongX = left.x == right.x; // anda em x para cruzar
    const float path = alongX ? to.x - from.x : to.z - from.z;
    const float need = alongX ? left.x - from.x : left.z - from.z;
    const float amount = std::abs(path) > 1e-6f ? need / path : -1.0f;
    const float ahead = amount >= 0 && amount <= 1 ? amount : 0.0f; // do outro lado: fica em frente a from
    const float at = alongX ? from.z + (to.z - from.z) * ahead : from.x + (to.x - from.x) * ahead;
    const float begin = alongX ? left.z : left.x, end = alongX ? right.z : right.x;
    if (std::abs(end - begin) < 1e-6f) return left;
    return blend(left, right, std::clamp((at - begin) / (end - begin), 0.0f, 1.0f));
}

// A busca passa pelo meio das regiões. Tira as dobras desnecessárias e leva as outras até onde a vista alcança.
void tighten(WalkMap& map, std::vector<Vec3>& points) {
    std::vector<Vec3> result{points.front()};
    for (size_t i = 1; i < points.size(); ++i) {
        const Vec3 at = result.back();
        if (i + 1 == points.size()) {
            result.push_back(points[i]);
            break;
        }
        if (same(points[i], at) || map.straight(at, points[i + 1])) continue;
        Vec3 seen = points[i], hidden = points[i + 1];
        if (map.straight(at, seen))
            for (int step = 0; step < 6; ++step) {
                const Vec3 middle = blend(seen, hidden, 0.5f);
                (map.straight(at, middle) ? seen : hidden) = middle;
            }
        // Só vale se dali ainda der para seguir.
        result.push_back(map.straight(seen, points[i + 1]) ? seen : points[i]);
    }
    points = std::move(result);
}

} // namespace

template <class F>
void PathSearch::eachExit(const Place& place, F&& use) {
    const WalkMap::Region region = map_->tile(place.tileX, place.tileZ).regions[place.region];
    const float cell = map_->cellSize();
    const auto side = [&](int32_t dx, int32_t dz) {
        const bool alongZ = dx != 0; // a borda corre em z
        const int32_t begin = alongZ ? region.z0 : region.x0, end = alongZ ? region.z1 : region.x1;
        const int32_t fixed = alongZ ? (dx > 0 ? region.x1 - 1 : region.x0) : (dz > 0 ? region.z1 - 1 : region.z0);
        const float edge = static_cast<float>(dx + dz > 0 ? fixed + 1 : fixed) * cell;
        Place next;
        Vec3 first, last;
        bool open = false;
        const auto finish = [&] {
            if (!open) return;
            open = false;
            // Indo para +x, a direita é +z; para +z, é -x.
            const bool swapped = alongZ ? dx < 0 : dz > 0;
            use(next, swapped ? last : first, swapped ? first : last);
        };
        for (int32_t at = begin; at < end; ++at) {
            const int32_t x = alongZ ? fixed : at, z = alongZ ? at : fixed;
            const WalkMap::Floor* beyond = nullptr;
            for (const WalkMap::Floor& floor : map_->column(x, z))
                if (floor.region == place.region) beyond = map_->neighbour(floor, x + dx, z + dz);
            if (!beyond) {
                finish();
                continue;
            }
            const float middle = (static_cast<float>(at) + 0.5f) * cell;
            const Vec3 point = alongZ ? Vec3{edge, beyond->height, middle} : Vec3{middle, beyond->height, edge};
            const Place other = map_->placeOf({x + dx, z + dz, beyond});
            if (open && !(other == next)) finish();
            if (!open) next = other, first = point;
            open = true;
            last = point;
        }
        finish();
    };
    side(1, 0);
    side(-1, 0);
    side(0, 1);
    side(0, -1);
}

void PathSearch::start(WalkMap& map, Vec3 from, Vec3 to) {
    map_ = &map;
    nodes_.clear();
    open_.clear();
    known_.clear();
    detour_ = false;
    best_ = 0;
    visited_ = useless_ = 0;
    arrived_ = checked_ = isolated_ = false;
    done_ = true;
    const auto snap = [&](Vec3 point, const WalkMap::Cell& cell) { // o próprio ponto, se houver chão embaixo dele
        const Vec3 middle = map.center(cell);
        const float half = map.cellSize() * 0.5f + 1e-4f;
        const bool inside = std::abs(middle.x - point.x) <= half && std::abs(middle.z - point.z) <= half;
        return inside ? Vec3{point.x, middle.y, point.z} : middle;
    };
    const auto begin = map.locate(from);
    if (!begin) return;
    const Place first = map.placeOf(*begin);
    from_ = snap(from, *begin);
    if (!same(from_, from)) detour_ = true;
    const auto end = map.locate(to);
    if (end) {
        goal_ = map.placeOf(*end);
        to_ = snap(to, *end);
    } else { // longe de qualquer chão: chega o mais perto que der
        goal_ = {0, 0, UINT32_MAX};
        to_ = to;
        checked_ = isolated_ = true;
    }
    nodes_.push_back({first, UINT32_MAX, from_, from_, from_, 0, false});
    known_[first] = 0;
    open_.push_back({length(to_ - from_), 0, 0});
    bestDistance_ = std::numeric_limits<float>::max();
    done_ = false;
}

// Sem isto, procurar um lugar inalcançável percorreria o mundo inteiro.
bool PathSearch::isolated(int& effort) {
    const Place start = nodes_[0].place;
    if (goal_ == start) return false;
    std::vector<Place> places{goal_};
    for (size_t i = 0; i < places.size(); ++i) {
        if (places.size() > kIsland) return false;
        bool found = false;
        eachExit(Place(places[i]), [&](const Place& next, Vec3, Vec3) {
            found |= next == start;
            if (std::ranges::find(places, next) == places.end()) places.push_back(next);
        });
        --effort;
        if (found) return false;
    }
    return true;
}

void PathSearch::reach(uint32_t from, const Place& place, Vec3 left, Vec3 right) {
    const Node& before = nodes_[from];
    const Vec3 entry = crossing(before.entry, to_, left, right);
    const float cost = before.cost + length(entry - before.entry);
    const auto [found, fresh] = known_.try_emplace(place, static_cast<uint32_t>(nodes_.size()));
    const uint32_t index = found->second;
    if (fresh) nodes_.push_back({});
    else if (nodes_[index].closed || nodes_[index].cost <= cost) return;
    nodes_[index] = {place, from, entry, left, right, cost, false};
    open_.push_back({cost + length(to_ - entry), cost, index});
    std::ranges::push_heap(open_, std::greater{}, &Open::total);
}

void PathSearch::visit(uint32_t index) {
    const Place place = nodes_[index].place;
    if (place == goal_) {
        arrived_ = true;
        best_ = index;
        return;
    }
    const WalkMap::Region& region = map_->tile(place.tileX, place.tileZ).regions[place.region];
    const float cell = map_->cellSize();
    const auto inside = [&](float v, int32_t a, int32_t b) {
        return std::clamp(v, (static_cast<float>(a) + 0.5f) * cell, (static_cast<float>(b) - 0.5f) * cell);
    };
    const Vec3 closest{inside(to_.x, region.x0, region.x1), region.height, inside(to_.z, region.z0, region.z1)};
    const float distance = length(closest - to_);
    ++useless_;
    if (distance < bestDistance_ - 0.01f) {
        bestDistance_ = distance;
        best_ = index;
        useless_ = 0;
    }
    eachExit(place, [&](const Place& next, Vec3 left, Vec3 right) { reach(index, next, left, right); });
}

bool PathSearch::advance(int& effort) {
    while (!done_ && effort > 0) {
        const uint32_t built = map_->built();
        if (!checked_) {
            isolated_ = isolated(effort);
            checked_ = true;
        } else if (open_.empty() || visited_ >= kMaxVisits || (isolated_ && useless_ > kPatience)) {
            done_ = true;
        } else {
            std::ranges::pop_heap(open_, std::greater{}, &Open::total);
            const Open next = open_.back();
            open_.pop_back();
            Node& node = nodes_[next.node];
            if (node.closed || next.cost > node.cost) continue; // havia um jeito melhor
            node.closed = true;
            ++visited_;
            --effort;
            visit(next.node);
            done_ = arrived_;
        }
        effort -= static_cast<int>(map_->built() - built) * kTileEffort;
    }
    return done_;
}

Path PathSearch::take() {
    Path path;
    path.complete = arrived_;
    if (nodes_.empty()) return path;

    Vec3 end = to_;
    if (!arrived_) {
        const Place place = nodes_[best_].place;
        const WalkMap::Region& region = map_->tile(place.tileX, place.tileZ).regions[place.region];
        const float cell = map_->cellSize();
        const auto nearest = [&](float v, int32_t a, int32_t b) {
            return std::clamp(static_cast<int32_t>(std::floor(std::clamp(v / cell, -1e6f, 1e6f))), a, b - 1);
        };
        const int32_t x = nearest(to_.x, region.x0, region.x1), z = nearest(to_.z, region.z0, region.z1);
        for (const WalkMap::Floor& floor : map_->column(x, z))
            if (floor.region == place.region) end = map_->center({x, z, &floor});
    }

    // Estica uma corda pelas passagens: ela só dobra nas quinas.
    std::vector<std::pair<Vec3, Vec3>> gates{{end, end}};
    for (uint32_t i = best_; nodes_[i].parent != UINT32_MAX; i = nodes_[i].parent) gates.emplace_back(nodes_[i].left, nodes_[i].right);
    std::ranges::reverse(gates);
    Vec3 apex = from_, left = from_, right = from_;
    size_t leftAt = 0, rightAt = 0;
    std::vector<Vec3> points{from_};
    const size_t limit = gates.size() * gates.size() + 8; // por garantia: números ruins não podem prender o jogo
    for (size_t i = 0, steps = 0; i < gates.size() && steps < limit; ++i, ++steps) {
        const auto [nextLeft, nextRight] = gates[i];
        if (turn(apex, right, nextRight) <= 0) {
            if (same(apex, right) || turn(apex, left, nextRight) >= 0) {
                right = nextRight;
                rightAt = i;
            } else {
                points.push_back(left);
                i = leftAt;
                apex = right = left;
                rightAt = leftAt;
                continue;
            }
        }
        if (turn(apex, left, nextLeft) >= 0) {
            if (same(apex, left) || turn(apex, right, nextLeft) <= 0) {
                left = nextLeft;
                leftAt = i;
            } else {
                points.push_back(right);
                i = rightAt;
                apex = left = right;
                leftAt = rightAt;
            }
        }
    }
    points.push_back(end);

    tighten(*map_, points);
    std::ranges::reverse(points); // e no outro sentido
    tighten(*map_, points);
    std::ranges::reverse(points);
    // Afasta um pouco as dobras das quinas, para o corpo não raspar.
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const Vec3 before = points[i] - points[i - 1], after = points[i] - points[i + 1];
        const Vec3 away = before * (1 / length(before)) + after * (1 / length(after));
        const float size = std::hypot(away.x, away.z);
        if (!(size > 0.05f)) continue;
        const Vec3 moved = points[i] + Vec3{away.x, 0, away.z} * (map_->cellSize() * 0.6f / size);
        if (map_->straight(points[i - 1], moved) && map_->straight(moved, points[i + 1])) points[i] = moved;
    }
    // Quem já está no chão não precisa ir até onde está.
    path.points.assign(points.begin() + (detour_ ? 0 : 1), points.end());
    return path;
}

Path findPath(WalkMap& map, Vec3 from, Vec3 to) {
    PathSearch search;
    search.start(map, from, to);
    int effort = std::numeric_limits<int>::max();
    while (!search.advance(effort)) effort = std::numeric_limits<int>::max();
    return search.take();
}

} // namespace eng
