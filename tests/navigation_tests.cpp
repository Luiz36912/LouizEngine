#include "check.h"

#include <engine/navigation/avoidance.h>
#include <engine/navigation/map.h>
#include <engine/navigation/search.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <random>
#include <ratio>
#include <span>
#include <utility>
#include <vector>

using namespace eng;

namespace {

struct Block {
    Vec3 center;
    Vec3 size;
    float tilt = 0; // graus em torno de x
    float turn = 0; // e de y
};

// Um mundo feito de blocos.
struct Blocks {
    std::vector<Block> list;

    void operator()(const Box& area, Obstacles& found) const {
        static constexpr std::array<std::array<int, 3>, 12> kFaces{{{0, 1, 3}, {0, 3, 2}, {4, 7, 5}, {4, 6, 7}, {0, 4, 5}, {0, 5, 1},
                                                                    {2, 3, 7}, {2, 7, 6}, {0, 2, 6}, {0, 6, 4}, {1, 5, 7}, {1, 7, 3}}};
        for (const Block& block : list) {
            const Quat rotation = axisAngle({0, 1, 0}, radians(block.turn)) * axisAngle({1, 0, 0}, radians(block.tilt));
            std::array<Vec3, 8> corners;
            for (int i = 0; i < 8; ++i)
                corners[static_cast<size_t>(i)] =
                    block.center + rotate(rotation, block.size * Vec3{i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f});
            const auto [left, right] = std::ranges::minmax(corners, {}, &Vec3::x);
            const auto [near, far] = std::ranges::minmax(corners, {}, &Vec3::z);
            if (right.x < area.min.x || left.x > area.max.x || far.z < area.min.z || near.z > area.max.z) continue;
            const auto first = static_cast<uint32_t>(found.points.size());
            for (const auto& face : kFaces)
                for (const int corner : face) found.points.push_back(corners[static_cast<size_t>(corner)]);
            found.pieces.push_back({first, 36, true});
        }
    }
};

const Block kGround{{0, -0.5f, 0}, {60, 1, 60}};

float lengthOf(Vec3 from, const Path& path) {
    float sum = 0;
    for (const Vec3 point : path.points) sum += length(point - std::exchange(from, point));
    return sum;
}

// Distância de um ponto a um bloco reto, visto de cima.
float gapTo(const Block& block, Vec3 p) {
    const float dx = std::max(std::abs(p.x - block.center.x) - block.size.x / 2, 0.0f);
    const float dz = std::max(std::abs(p.z - block.center.z) - block.size.z / 2, 0.0f);
    return std::hypot(dx, dz);
}

void openGround() {
    WalkMap map({}, Blocks{{kGround}});
    const Path path = findPath(map, {-20, 0, -13}, {21, 0, 17});
    CHECK(path.complete && path.points.size() == 1); // em linha reta
    CHECK(length(path.points.back() - Vec3{21, 0, 17}) < 0.01f);

    CHECK(findPath(map, {0, 1, 0}, {3, 1.5f, 3}).complete);        // do meio do corpo
    CHECK(!findPath(map, {0, 0, 0}, {100, 0, 0}).complete);        // fora do chão: vai até a beirada
    CHECK(findPath(map, {0, 0, 0}, {100, 0, 0}).points.back().x > 28);
    CHECK(findPath(map, {200, 0, 0}, {0, 0, 0}).points.empty());   // quem procura está no nada
    const float bad = std::numeric_limits<float>::quiet_NaN();
    CHECK(findPath(map, {bad, 0, 0}, {0, 0, 0}).points.empty());
    CHECK(!findPath(map, {0, 0, 0}, {bad, 0, 0}).complete);
}

void aroundWalls() {
    const Block wall{{0, 1.5f, 2}, {1, 3, 30}};
    WalkMap map({}, Blocks{{kGround, wall}});
    const Vec3 from{-5, 0, 0}, to{5, 0, 0};
    const Path path = findPath(map, from, to);
    CHECK(path.complete && path.points.size() >= 2 && path.points.size() <= 4);
    const float best = 2 * std::hypot(4.5f, 13.0f) + 1; // rente à quina de z = -13
    const float walked = lengthOf(from, path);
    CHECK(walked > best && walked < best * 1.1f);
    Vec3 at = from;
    for (const Vec3 point : path.points) { // o corpo não encosta na parede
        for (int i = 0; i <= 100; ++i) CHECK(gapTo(wall, blend(at, point, static_cast<float>(i) / 100)) > 0.3f);
        at = point;
    }

    // Uma porta de 1,2 basta para uma pessoa, mas não para um gigante.
    const Blocks door{{kGround, {{0, 1.5f, -15.6f}, {1, 3, 30}}, {{0, 1.5f, 15.6f}, {1, 3, 30}}}};
    WalkMap person({}, door);
    const Path through = findPath(person, from, to);
    CHECK(through.complete && lengthOf(from, through) < 10.2f);
    WalkMap giant({.radius = 1.5f, .height = 5}, door);
    CHECK(!findPath(giant, from, to).complete);
    // Teto baixo.
    Blocks low = door;
    low.list.push_back({{0, 2.5f, 0}, {1, 1.4f, 1.2f}});
    WalkMap tall({}, low);
    CHECK(!findPath(tall, from, to).complete);
    WalkMap child({.radius = 0.3f, .height = 1.2f}, low);
    CHECK(findPath(child, from, to).complete);
}

void floorsAndRamps() {
    // Uma laje a 4 de altura, com uma rampa, e gente embaixo.
    const float angle = 25;
    const float run = 4 / std::tan(radians(angle));
    Blocks house{{kGround, {{0, 3.9f, 0}, {10, 0.2f, 10}}}};
    house.list.push_back({{0, 2 - 0.1f / std::cos(radians(angle)), -5 - run / 2}, {2, 0.2f, 4 / std::sin(radians(angle))}, -angle});
    WalkMap map({}, house);
    const Vec3 below{0, 0, 3}, above{0, 4, 3};
    const auto ground = map.locate(below), roof = map.locate(above);
    CHECK(ground && std::abs(ground->floor->height) < 0.01f);
    CHECK(roof && std::abs(roof->floor->height - 4) < 0.01f);
    const Path up = findPath(map, below, above);
    CHECK(up.complete && lengthOf(below, up) > 2 * run * 0.95f && lengthOf(below, up) < 2 * run + 22);
    CHECK(std::abs(up.points.back().y - 4) < 0.01f);
    CHECK(findPath(map, above, below).complete);

    house.list.pop_back(); // sem a rampa, só dá para chegar embaixo
    WalkMap broken({}, house);
    const Path none = findPath(broken, {0, 0, -20}, above);
    CHECK(!none.complete && !none.points.empty() && std::hypot(none.points.back().x, none.points.back().z - 3) < 1);

    // Degraus de 0,5 sim; de 0,8 não. Rampa íngreme demais, não.
    for (const auto& [step, passes] : {std::pair{0.5f, true}, std::pair{0.8f, false}}) {
        Blocks stairs{{kGround}};
        for (int i = 0; i < 6; ++i) {
            const float height = step * static_cast<float>(i + 1);
            stairs.list.push_back({{0, height / 2, 5 + static_cast<float>(i) * 1.5f}, {4, height, 1.5f}});
        }
        WalkMap climb({}, stairs);
        CHECK(findPath(climb, {0, 0, 0}, {0, step * 6, 12.5f}).complete == passes);
    }
    WalkMap steep({}, Blocks{{kGround, {{0, 0, 10}, {6, 0.2f, 20}, -60}}});
    const auto cell = steep.locate({0, 8, 14.6f});
    CHECK(!cell || cell->floor->height < 1);
}

// O caminho nunca é muito maior que o melhor possível, em lugares cheios de obstáculos.
void clutter() {
    std::mt19937 random(3);
    std::uniform_real_distribution<float> place(-28, 28), size(0.5f, 5), angle(0, 90);
    Blocks blocks{{kGround}};
    for (int i = 0; i < 90; ++i) blocks.list.push_back({{place(random), 1, place(random)}, {size(random), 2.5f, size(random)}, 0, angle(random)});
    WalkMap map({}, blocks);

    // Referência: todas as células, uma a uma.
    const auto reference = [&](Vec3 from, Vec3 to) {
        const auto begin = map.locate(from), end = map.locate(to);
        constexpr int kSide = 260;
        const auto index = [](int32_t x, int32_t z) { return static_cast<size_t>((z + kSide / 2) * kSide + x + kSide / 2); };
        std::vector<float> cost(size_t{kSide} * kSide, 1e9f);
        std::vector<std::pair<float, std::pair<int32_t, int32_t>>> open{{0.0f, {begin->x, begin->z}}};
        cost[index(begin->x, begin->z)] = 0;
        while (!open.empty()) {
            std::ranges::pop_heap(open, std::greater{});
            const auto [spent, cell] = open.back();
            open.pop_back();
            const auto [x, z] = cell;
            if (x == end->x && z == end->z) return spent * map.cellSize();
            if (spent > cost[index(x, z)]) continue;
            const auto floors = map.column(x, z);
            const WalkMap::Floor own = *std::ranges::min_element(floors, {}, [](const auto& f) { return std::abs(f.height); });
            for (int dx = -1; dx <= 1; ++dx)
                for (int dz = -1; dz <= 1; ++dz) {
                    if (!map.neighbour(own, x + dx, z + dz) || !map.neighbour(own, x + dx, z) || !map.neighbour(own, x, z + dz)) continue;
                    const float next = spent + std::hypot(static_cast<float>(dx), static_cast<float>(dz));
                    if (next >= cost[index(x + dx, z + dz)]) continue;
                    cost[index(x + dx, z + dz)] = next;
                    open.push_back({next, {x + dx, z + dz}});
                    std::ranges::push_heap(open, std::greater{});
                }
        }
        return -1.0f;
    };
    float worst = 0, total = 0;
    int count = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec3 from{place(random), 0, place(random)}, to{place(random), 0, place(random)};
        const auto begin = map.locate(from), end = map.locate(to);
        if (!begin || !end || std::abs(begin->floor->height) > 0.1f || std::abs(end->floor->height) > 0.1f) continue;
        const Vec3 a = map.center(*begin), b = map.center(*end);
        const Path path = findPath(map, a, b);
        const float best = reference(a, b);
        CHECK(path.complete == (best >= 0));
        if (!path.complete || best < 2) continue;
        const float ratio = lengthOf(a, path) / best;
        worst = std::max(worst, ratio), total += ratio, ++count;
        Vec3 at = a;
        for (const Vec3 point : path.points) { // sem atravessar nada
            for (int k = 0; k <= 50; ++k) {
                const auto cell = map.locate(blend(at, point, static_cast<float>(k) / 50));
                CHECK(cell && length(map.center(*cell) - blend(at, point, static_cast<float>(k) / 50)) < map.cellSize() * 1.3f);
            }
            at = point;
        }
    }
    CHECK(count > 25 && worst < 1.03f && total / static_cast<float>(count) < 1); // sem ângulos fixos, costuma ser menor
}

void changes() {
    Blocks blocks{{kGround, {{0, 1.5f, 0}, {1, 3, 60}}}};
    WalkMap map({}, [&](const Box& area, Obstacles& found) { blocks(area, found); });
    CHECK(!findPath(map, {-5, 0, 0}, {5, 0, 0}).complete);
    const uint32_t before = map.built();
    blocks.list[1] = {{0, 1.5f, -15}, {1, 3, 30}}; // abriu metade
    map.changed({{-0.5f, 0, 0}, {0.5f, 3, 30}});
    CHECK(findPath(map, {-5, 0, 5}, {5, 0, 5}).complete);
    CHECK(map.built() > before && map.built() - before <= 12); // só o que mudou

    // Aos poucos dá o mesmo resultado.
    WalkMap fresh({}, blocks);
    PathSearch search;
    search.start(fresh, {-20, 0, -20}, {20, 0, -20});
    int turns = 0;
    for (bool done = false; !done; ++turns) {
        int effort = 50;
        done = search.advance(effort);
    }
    const Path slow = search.take(), fast = findPath(map, {-20, 0, -20}, {20, 0, -20});
    CHECK(turns > 5 && slow.complete && slow.points == fast.points);
}

// Quem está em cima de uma caixa não faz a busca percorrer o mundo.
void unreachable() {
    Blocks blocks{{{{0, -0.5f, 0}, {2000, 1, 2000}}, {{30, 1.5f, 0}, {4, 3, 4}}}};
    WalkMap map({}, blocks);
    const Path path = findPath(map, {0, 0, 0}, {30, 3, 0});
    CHECK(!path.complete && !path.points.empty() && gapTo(blocks.list[1], path.points.back()) < 1);
    CHECK(map.built() < 40);
}

// Pessoas que se cruzam desviam sem se encostar.
void crowd() {
    struct Person {
        Vec3 position, velocity, goal;
    };
    for (const int count : {2, 3, 8, 14}) {
        std::vector<Person> people;
        for (int i = 0; i < count; ++i) { // em roda, cada um vai para o lado oposto
            const float angle = static_cast<float>(i) / static_cast<float>(count) * 6.2831853f;
            const Vec3 at{std::cos(angle) * 9, 0, std::sin(angle) * 9};
            people.push_back({at, {}, -at});
        }
        float closest = 100;
        int steps = 0;
        for (bool moving = true; moving && steps < 60 * 30; ++steps) {
            moving = false;
            std::vector<Vec3> next;
            for (const Person& person : people) {
                std::vector<Neighbour> others;
                for (const Person& other : people)
                    if (&other != &person) others.push_back({other.position, other.velocity, 0.5f, true});
                const Vec3 path = person.goal - person.position;
                const float left = length(path);
                moving |= left > 0.5f;
                next.push_back(left > 0.5f ? avoid(person.position, person.velocity, 0.5f, path * (4 / left), others, {}) : Vec3{});
            }
            for (size_t i = 0; i < people.size(); ++i) {
                people[i].velocity = next[i];
                people[i].position += next[i] * (1 / 60.0f);
            }
            for (size_t i = 0; i < people.size(); ++i)
                for (size_t k = 0; k < i; ++k) closest = std::min(closest, length(people[i].position - people[k].position));
        }
        CHECK(steps < 60 * 10 && closest > 1);
    }
    // Sem espaço dos lados, não sai do caminho.
    const Neighbour ahead{{3, 0, 0}, {}, 0.5f, false};
    const Vec3 squeezed = avoid({}, {4, 0, 0}, 0.5f, {4, 0, 0}, std::span(&ahead, 1), [](Vec3) { return false; });
    CHECK(squeezed.z == 0);
}

// Em um mundo grande. Com qualquer argumento, mostra quanto demorou.
void bigWorld(bool report) {
    std::mt19937 random(8);
    std::uniform_real_distribution<float> place(-115, 115), size(0.5f, 4), angle(0, 90);
    Blocks blocks{{{{0, -0.5f, 0}, {240, 1, 240}}}};
    for (int i = 0; i < 500; ++i) blocks.list.push_back({{place(random), 1, place(random)}, {size(random), 2.5f, size(random)}, 0, angle(random)});
    WalkMap map({}, blocks);
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    auto start = Clock::now();
    for (int x = -8; x < 8; ++x)
        for (int z = -8; z < 8; ++z) map.tile(x, z);
    const double tiles = since(start) / 256;
    size_t regions = 0;
    for (int x = -8; x < 8; ++x)
        for (int z = -8; z < 8; ++z) regions += map.tile(x, z).regions.size();
    start = Clock::now();
    int complete = 0;
    for (int i = 0; i < 200; ++i) complete += findPath(map, {place(random), 0, place(random)}, {place(random), 0, place(random)}).complete;
    if (report) std::printf("ladrilho %.3f ms (%zu regiões no mapa), caminho %.3f ms, %d de 200 completos\n", tiles, regions, since(start) / 200, complete);
    CHECK(complete > 150);
}

} // namespace

int main(int argc, char**) {
    openGround();
    aroundWalls();
    floorsAndRamps();
    clutter();
    changes();
    unreachable();
    crowd();
    bigWorld(argc > 1);
    return testResult();
}
