#include <engine/scene_navigation/walkers.h>

#include <engine/navigation/avoidance.h>
#include <engine/scene/components.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace eng {
namespace {

constexpr int kEffort = 600;         // por passo, em PathSearch: cerca de 1 ms
constexpr float kNear = 0.1f;        // chegou
constexpr float kReplan = 0.25f;     // segundos entre cálculos para quem segue alguém
constexpr uint32_t kIdleSteps = 8;   // quem está parado só confere o chão de vez em quando
constexpr size_t kMaxNeighbours = 8; // de quem se desvia ao mesmo tempo
constexpr int kGiveUp = 6;           // segundos sem sair do lugar

float flat(Vec3 v) { return std::hypot(v.x, v.z); }

} // namespace

WalkerSize walkerSize(const Character& character) {
    const float radius = std::ceil(std::clamp(character.radius, 0.05f, 10.0f) * 20 - 0.01f) / 20;
    const float height = std::ceil(std::clamp(character.height, radius * 2, 100.0f) * 10 - 0.01f) / 10;
    return {radius, height, kStepHeight, kMaxSlope};
}

WalkMap::Source obstaclesOf(const PhysicsWorld& physics) {
    return [&physics](const Box& area, Obstacles& found) {
        physics.still(area, [&](std::span<const Vec3> points, bool solid) {
            found.pieces.push_back({static_cast<uint32_t>(found.points.size()), static_cast<uint32_t>(points.size()), solid});
            found.points.insert(found.points.end(), points.begin(), points.end());
        });
    };
}

WalkMap& Walkers::mapFor(const Character& character) {
    const WalkerSize size = walkerSize(character);
    auto& map = maps_[{static_cast<int>(std::lround(size.radius * 20)), static_cast<int>(std::lround(size.height * 10))}];
    if (!map) map = std::make_unique<WalkMap>(size, obstaclesOf(physics_));
    return *map;
}

void Walkers::walkTo(Entity entity, const Order& order) {
    const auto [found, fresh] = walkers_.try_emplace(entity.index);
    Walker& walker = found->second;
    if (fresh || walker.entity != entity) {
        walker = {};
        walker.entity = entity;
        if (searching_ == entity.index) searching_ = UINT32_MAX;
        if (const Transform* transform = world_.find<Transform>(entity)) walker.last = walker.checkedAt = transform->position;
    }
    walker.order = order; // o caminho que já tem serve até o novo ficar pronto
}

void Walkers::stop(Entity entity) {
    const auto found = walkers_.find(entity.index);
    if (found == walkers_.end() || found->second.entity != entity) return;
    walkers_.erase(found);
    if (searching_ == entity.index) searching_ = UINT32_MAX;
}

bool Walkers::walking(Entity entity) const {
    const auto found = walkers_.find(entity.index);
    return found != walkers_.end() && found->second.entity == entity;
}

Path Walkers::findPath(Vec3 from, Vec3 to, const Character& character) {
    updateMaps();
    return eng::findPath(mapFor(character), from, to);
}

void Walkers::finish(Walker& walker, bool reached) {
    arrivals_.push_back({walker.entity, reached});
    walker.entity = {}; // step() a remove
}

void Walkers::plan(Walker& walker) {
    if (std::exchange(walker.waiting, true)) return;
    queue_.push_back(walker.entity.index);
}

// O cenário mudou: refaz os pedaços do mapa e os caminhos que passam por ali.
void Walkers::updateMaps() {
    const std::vector<Box> changes = physics_.takeStillChanges();
    if (changes.empty() || maps_.empty()) return;
    for (const Box& change : changes)
        for (auto& [size, map] : maps_) map->changed(change);
    if (searching_ != UINT32_MAX) { // recomeça
        queue_.push_front(searching_);
        searching_ = UINT32_MAX;
    }
    for (auto& [index, walker] : walkers_) {
        const Transform* transform = world_.find<Transform>(walker.entity);
        if (!walker.hasPath || !transform) continue;
        Vec3 at = transform->position;
        bool touched = false;
        for (size_t i = walker.next; i < walker.path.points.size() && !touched; ++i) {
            const Vec3 to = walker.path.points[i];
            constexpr float kMargin = 1;
            touched = std::ranges::any_of(changes, [&](const Box& box) {
                return std::max(at.x, to.x) + kMargin > box.min.x && std::min(at.x, to.x) - kMargin < box.max.x &&
                       std::max(at.z, to.z) + kMargin > box.min.z && std::min(at.z, to.z) - kMargin < box.max.z;
            });
            at = to;
        }
        if (touched || !walker.path.complete) plan(walker);
    }
}

// Junta todos os personagens e completa os que acabaram de surgir.
void Walkers::prepare() {
    people_.clear();
    fresh_.clear();
    world_.each<const Character, const Transform>([&](Entity entity, const Character& character, const Transform& transform) {
        if (world_.has<Parent>(entity) || world_.has<Seated>(entity)) return;
        const Motion* motion = world_.find<Motion>(entity);
        if (!motion) fresh_.push_back(entity);
        const bool walks = walking(entity);
        Vec3 velocity = motion ? motion->velocity : Vec3{};
        if (walks) velocity = walkers_.at(entity.index).velocity; // sem o que as paredes tiraram
        people_.push_back({entity, transform.position, velocity, character.radius, character.height, walks});
    });
    for (const Entity entity : fresh_) {
        world_.add<Motion>(entity);
        if (!world_.has<Body>(entity))
            world_.add<Body>(entity, bodyFor(world_.get<Character>(entity), world_.get<Transform>(entity).scale));
    }
    std::ranges::sort(people_, {}, [](const Person& person) { return person.position.x; });
}

void Walkers::search() {
    int effort = kEffort;
    while (effort > 0) {
        if (searching_ == UINT32_MAX) {
            if (queue_.empty()) return;
            const uint32_t index = queue_.front();
            queue_.pop_front();
            const auto found = walkers_.find(index);
            if (found == walkers_.end() || !found->second.waiting) continue; // desistiu
            const Walker& walker = found->second;
            const Character& character = world_.get<Character>(walker.entity);
            WalkMap& map = mapFor(character);
            const uint32_t built = map.built();
            search_.start(map, world_.get<Transform>(walker.entity).position - Vec3{0, character.height * 0.5f, 0}, walker.planned);
            effort -= static_cast<int>(map.built() - built) * PathSearch::kTileEffort + 1;
            searching_ = index;
        }
        if (!search_.advance(effort)) return; // continua no próximo passo
        const auto found = walkers_.find(std::exchange(searching_, UINT32_MAX));
        if (found == walkers_.end()) continue;
        Walker& walker = found->second;
        walker.waiting = false;
        walker.path = search_.take();
        walker.next = 0;
        walker.hasPath = true;
        walker.replanIn = kReplan;
    }
}

std::span<const Walkers::Step> Walkers::step(float seconds) {
    ++tick_;
    steps_.clear();
    std::erase_if(walkers_, [&](const auto& entry) {
        const Entity entity = entry.second.entity;
        return !world_.alive(entity) || !world_.has<Character>(entity) || !world_.has<Transform>(entity);
    });
    prepare();
    updateMaps();
    search();
    for (auto& [index, walker] : walkers_) think(walker, seconds);

    for (const Person& person : people_) {
        if (world_.has<Controls>(person.entity)) continue;
        const auto found = walkers_.find(person.entity.index);
        if (found != walkers_.end() && found->second.entity == person.entity) {
            steps_.push_back({person.entity, found->second.velocity, found->second.ghostFor > 0});
            continue;
        }
        const Motion& motion = world_.get<Motion>(person.entity);
        const bool still = motion.grounded && motion.ride.platform == Entity{} && flat(motion.velocity) < 0.01f;
        if (!still || (tick_ + person.entity.index) % kIdleSteps == 0) steps_.push_back({person.entity, {}, false});
    }
    std::ranges::sort(steps_, {}, [](const Step& step) { return step.entity.index; });
    return steps_;
}

void Walkers::think(Walker& walker, float seconds) {
    const Character& character = world_.get<Character>(walker.entity);
    const Vec3 position = world_.get<Transform>(walker.entity).position;
    const Vec3 feet = position - Vec3{0, character.height * 0.5f, 0};
    walker.before = std::exchange(walker.velocity, {});
    walker.replanIn -= seconds;
    walker.ghostFor -= seconds;

    Vec3 goal = walker.order.point;
    float distance = std::max(walker.order.distance, kNear);
    if (walker.order.target != Entity{}) {
        const Transform* target = world_.find<Transform>(walker.order.target);
        if (!target) return finish(walker, false);
        goal = target->position;
        if (const Character* other = world_.find<Character>(walker.order.target)) {
            goal.y -= other->height * 0.5f;
            distance = std::max(distance, character.radius + other->radius + 0.3f);
        }
    }
    const float left = flat(goal - feet);
    if (left <= distance && std::abs(goal.y - feet.y) < character.height) return finish(walker, true);

    if (length(position - std::exchange(walker.last, position)) > character.radius + character.speed * seconds * 4 && walker.hasPath)
        plan(walker); // um script a pôs em outro lugar
    const bool moved = length(goal - walker.planned) > std::max(0.3f, left * 0.15f);
    if (!walker.waiting && (!walker.hasPath || (moved && walker.replanIn <= 0))) plan(walker);
    if (walker.waiting && searching_ != walker.entity.index) walker.planned = goal; // o mais atual, enquanto não começa
    if (walker.hasPath) follow(walker, character, feet, left, seconds);
}

void Walkers::follow(Walker& walker, const Character& character, Vec3 feet, float left, float seconds) {
    const std::vector<Vec3>& points = walker.path.points;
    WalkMap& map = mapFor(character);
    const bool look = (tick_ + walker.entity.index) % 4 == 0; // olhar adiante a cada passo seria à toa
    while (walker.next + 1 < points.size()) {
        const Vec3 corner = points[walker.next];
        const Vec3 after = points[walker.next + 1] - corner;
        const Vec3 past = feet - corner;
        const float away = flat(past);
        const bool passed = away < map.cellSize() || (away < character.radius * 2 && past.x * after.x + past.z * after.z > 0);
        if (!passed && !(look && map.straight(feet, points[walker.next + 1]))) break;
        ++walker.next;
    }
    const Motion& motion = world_.get<Motion>(walker.entity);
    const bool ends = walker.next + 1 >= points.size();
    if (points.empty() || (ends && flat(points.back() - feet) <= kNear)) {
        if (walker.waiting || (points.empty() && !motion.grounded)) return; // caindo: espera chegar ao chão
        const bool fixed = walker.order.target == Entity{};
        if (fixed && length(walker.planned - walker.order.point) > 0.3f) return plan(walker); // era o caminho da ordem anterior
        if (points.empty() || !walker.path.complete) return finish(walker, false);
        if (fixed) return finish(walker, true); // o ponto pedido fica rente a uma parede
        if (walker.replanIn < -1) return finish(walker, false); // ela está em um lugar aonde não dá para ir
        if (walker.replanIn <= 0) plan(walker);
        return;
    }

    const Vec3 path = points[walker.next] - feet;
    const float speed = std::min(walker.order.speed > 0 ? walker.order.speed : character.speed, character.speed);
    const float pace = ends ? std::min(speed, flat(path) / seconds) : speed;
    const Vec3 wanted = Vec3{path.x, 0, path.z} * (pace / std::max(flat(path), 1e-4f));
    walker.velocity = walker.ghostFor > 0 ? wanted : around(walker, character, feet + Vec3{0, character.height * 0.5f, 0}, wanted, map);

    walker.checkIn -= seconds;
    if (walker.checkIn > 0) return;
    walker.checkIn = 1;
    const float moved = length(feet - std::exchange(walker.checkedAt, feet));
    if (moved > speed * 0.2f) {
        walker.stuck = 0;
        return;
    }
    // Não sai do lugar: talvez alguém já esteja no destino; senão, tenta outro caminho e depois passa por dentro dos outros.
    if (left < 1 + character.radius * 3 && walker.path.complete) return finish(walker, true);
    if (++walker.stuck >= kGiveUp) return finish(walker, false);
    if (walker.stuck > 1) walker.ghostFor = 1.5f;
    plan(walker);
}

Vec3 Walkers::around(const Walker& walker, const Character& character, Vec3 position, Vec3 wanted, WalkMap& map) const {
    const float reach = character.speed * 2 + 2;
    std::array<Neighbour, kMaxNeighbours> near;
    std::array<float, kMaxNeighbours> away{};
    size_t count = 0;
    const auto begin = std::ranges::lower_bound(people_, position.x - reach, {}, [](const Person& person) { return person.position.x; });
    for (auto other = begin; other != people_.end() && other->position.x < position.x + reach; ++other) {
        if (other->entity == walker.entity || other->entity == walker.order.target) continue;
        const Vec3 path = other->position - position;
        const float distance = flat(path);
        if (distance > reach || std::abs(path.y) > (character.height + other->height) * 0.5f) continue;
        size_t slot = count;
        if (count == kMaxNeighbours) { // fica com os mais próximos
            slot = static_cast<size_t>(std::ranges::max_element(away) - away.begin());
            if (away[slot] <= distance) continue;
        } else ++count;
        near[slot] = {other->position, {other->velocity.x, 0, other->velocity.z}, other->radius, other->walking};
        away[slot] = distance;
    }
    if (count == 0) return wanted;
    const Vec3 down{0, character.height * 0.5f, 0};
    return avoid(position, walker.before, character.radius, wanted, std::span(near).first(count),
                 [&](Vec3 point) { return map.straight(position - down, point - down); });
}

} // namespace eng
