#include "check.h"

#include <engine/ecs/world.h>

#include <iterator>
#include <map>
#include <memory>
#include <random>

using namespace eng;

namespace {

struct Position {
    int value = 0;
};
struct Speed {
    int value = 0;
};
struct Owner {
    std::unique_ptr<int> value; // componente que não pode ser copiado
};

void lifetime() {
    World world;
    const Entity a = world.create();
    const Entity b = world.create();
    world.add<Position>(a, {1});
    world.add<Position>(b, {2});
    world.destroy(a);
    CHECK(!world.alive(a) && world.alive(b) && world.size() == 1);
    CHECK(!world.find<Position>(a) && world.get<Position>(b).value == 2);

    const Entity c = world.create(); // reaproveita o lugar de a
    CHECK(c.index == a.index && c != a);
    CHECK(!world.has<Position>(c) && !world.alive(a));
    world.destroy(a); // referência antiga não atinge a nova
    CHECK(world.alive(c));
    CHECK(throws<std::logic_error>([&] { world.add<Position>(a); }));
    CHECK(throws<std::logic_error>([&] { world.get<Speed>(c); }));
    CHECK(!world.alive(Entity{}));

    world.add<Owner>(c, {std::make_unique<int>(5)});
    CHECK(*world.get<Owner>(c).value == 5);
}

void iteration() {
    World world;
    for (int i = 0; i < 10; ++i) {
        const Entity entity = world.create();
        world.add<Position>(entity, {i});
        if (i % 3 == 0) world.add<Speed>(entity, {100});
    }
    int visits = 0;
    world.each<Position, const Speed>([&](Entity, Position& position, const Speed& speed) {
        position.value += speed.value;
        ++visits;
    });
    CHECK(visits == 4);
    int total = 0;
    world.each<Position>([&](Entity, const Position& position) { total += position.value; });
    CHECK(total == 45 + 400);
    CHECK(throws<std::logic_error>([&] { world.each<Position>([&](Entity, Position&) { world.create(); }); }));
    world.create(); // a proteção se desfaz mesmo depois da exceção
}

// Operações aleatórias comparadas com uma estrutura simples.
void randomized() {
    World world;
    std::map<uint32_t, std::pair<Entity, int>> expected;
    std::mt19937 random(1);
    for (int step = 0; step < 20000; ++step) {
        const uint32_t action = random() % 4;
        if (action < 2 || expected.empty()) {
            const Entity entity = world.create();
            world.add<Position>(entity, {step});
            expected[entity.index] = {entity, step};
        } else {
            auto victim = std::next(expected.begin(), static_cast<std::ptrdiff_t>(random() % expected.size()));
            if (action == 2) world.destroy(victim->second.first);
            else world.remove<Position>(victim->second.first);
            expected.erase(victim);
        }
    }
    size_t visited = 0;
    bool same = true;
    world.each<Position>([&](Entity entity, const Position& position) {
        ++visited;
        const auto found = expected.find(entity.index);
        same &= found != expected.end() && found->second.first == entity && found->second.second == position.value;
    });
    CHECK(same && visited == expected.size());
}

} // namespace

int main() {
    lifetime();
    iteration();
    randomized();
    return testResult();
}
