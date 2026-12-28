#include "check.h"

#include <engine/assets/mesh.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/components.h>
#include <engine/scene_navigation/walkers.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <map>
#include <ratio>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;

// Um mundo pequeno em que os personagens andam como em uma partida.
struct Stage {
    World world;
    PhysicsWorld physics{world, PhysicsWorld::Mode::Simulate};
    Walkers walkers{world, physics};
    std::map<uint32_t, bool> arrived; // por Entity::index: chegou ou desistiu
    float closest = 100;              // entre dois personagens
    double slowest = 0;               // passo de Walkers, em ms

    Entity block(Vec3 position, Vec3 size, const char* motion = "static") {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position, .scale = size});
        world.add<Body>(entity, {.motion = StringId(motion)});
        return entity;
    }
    Entity person(Vec3 feet, float speed = 4) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = feet + Vec3{0, 1.02f, 0}});
        world.add<Character>(entity, {.speed = speed});
        return entity;
    }
    Vec3 at(Entity entity) const { return world.find<Transform>(entity)->position; }

    // Até todos chegarem ou o tempo acabar; devolve os segundos.
    float run(float seconds, const std::function<void()>& each = {}) {
        const int steps = static_cast<int>(seconds / kStep);
        for (int i = 0; i < steps; ++i) {
            if (each) each();
            const auto start = std::chrono::steady_clock::now();
            const auto moves = walkers.step(kStep);
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            for (const Walkers::Step& step : moves) {
                Transform& transform = world.get<Transform>(step.entity);
                Motion& motion = world.get<Motion>(step.entity);
                const CharacterState after = physics.moveCharacter(step.entity, {}, {transform.position, motion.velocity, motion.grounded, motion.ride},
                                                                   {step.velocity, 0, step.ghost}, kStep);
                transform.position = after.position;
                motion = {after.velocity, after.grounded, after.ride};
            }
            physics.step(kStep);
            world.each<Motion, Transform>([&](Entity, Motion& motion, Transform& transform) {
                if (motion.ride.platform != Entity{}) transform = physics.carried(transform, motion.ride);
            });
            for (const Walkers::Arrival& arrival : walkers.takeArrivals()) arrived[arrival.entity.index] = arrival.reached;
            bool walking = false;
            std::vector<Vec3> all;
            world.each<const Character, const Transform>([&](Entity entity, const Character&, const Transform& transform) {
                walking |= walkers.walking(entity);
                for (const Vec3 other : all) closest = std::min(closest, length(other - transform.position));
                all.push_back(transform.position);
            });
            if (!walking && !each) return static_cast<float>(i) * kStep;
        }
        return seconds;
    }
    bool reached(Entity entity) const { return arrived.contains(entity.index) && arrived.at(entity.index); }
    bool gaveUp(Entity entity) const { return arrived.contains(entity.index) && !arrived.at(entity.index); }
    float away(Entity entity, Vec3 from) const { return std::hypot(at(entity).x - from.x, at(entity).z - from.z); }
};

void aroundWall() {
    Stage stage;
    stage.block({0, -0.5f, 0}, {60, 1, 60});
    stage.block({0, 1.5f, 2}, {1, 3, 30});
    const Entity person = stage.person({-5, 0, 0});
    const Entity idle = stage.person({8, 0, 8});
    stage.walkers.walkTo(person, {.point = {5, 0, 0}});
    CHECK(stage.walkers.walking(person) && !stage.walkers.walking(idle));
    const float time = stage.run(20);
    CHECK(stage.reached(person) && stage.away(person, {5, 0, 0}) < 0.15f && time < 8);
    CHECK(stage.world.has<Body>(person) && stage.at(idle).y > 0.99f && stage.at(idle).y < 1.05f);

    // Devagar, e parando antes.
    stage.walkers.walkTo(person, {.point = {5, 0, 9}, .speed = 1.5f, .distance = 3});
    CHECK(std::abs(stage.run(20) - 4) < 0.5f && std::abs(stage.away(person, {5, 0, 9}) - 3) < 0.1f);
    stage.walkers.walkTo(person, {.point = {-5, 0, 0}});
    stage.run(0.5f, [] {});
    stage.walkers.stop(person);
    const Vec3 here = stage.at(person);
    stage.run(0.5f, [] {});
    CHECK(length(stage.at(person) - here) < 0.01f);

    // Um lugar aonde não dá para ir: chega perto e avisa.
    stage.block({15, 1.5f, 0}, {4, 3, 4});
    stage.walkers.walkTo(person, {.point = {15, 3, 0}});
    stage.run(20);
    CHECK(stage.gaveUp(person) && stage.away(person, {15, 0, 0}) < 4);
    stage.world.destroy(person); // no meio de uma ordem
    stage.walkers.walkTo(person, {.point = {}});
    stage.run(0.1f);
}

void following() {
    Stage stage;
    stage.block({0, -0.5f, 0}, {60, 1, 60});
    stage.block({0, 1.5f, 0}, {1, 3, 12});
    const Entity prey = stage.person({-8, 0, 0}), hunter = stage.person({8, 0, 0}, 6);
    stage.walkers.walkTo(hunter, {.target = prey, .distance = 2});
    float turn = 0;
    int near = 0;
    stage.run(12, [&] { // foge em volta da parede, a 3 por segundo
        turn += kStep * 3 / 9;
        stage.walkers.walkTo(prey, {.point = {-8 * std::cos(turn), 0, 9 * std::sin(turn)}});
        if (!stage.walkers.walking(hunter)) ++near;
        stage.walkers.walkTo(hunter, {.target = prey, .distance = 2});
    });
    CHECK(near > 60 && length(stage.at(hunter) - stage.at(prey)) < 2.6f);
    stage.walkers.walkTo(hunter, {.target = prey, .distance = 0.5f});
    stage.world.destroy(prey);
    stage.run(1);
    CHECK(stage.gaveUp(hunter));
}

// O mapa acompanha portas, caixas e paredes que aparecem.
void changingWorld() {
    Stage stage;
    stage.block({0, -0.5f, 0}, {60, 1, 60});
    stage.block({0, 1.5f, -8.7f}, {1, 3, 16});  // passagens em z = 0 e no fim, em z = -17
    stage.block({0, 1.5f, 15.7f}, {1, 3, 30});
    const Entity door = stage.block({0, 1.5f, 6}, {0.4f, 3, 1.4f}, "kinematic"); // aberta
    const Entity person = stage.person({-6, 0, 0});
    stage.walkers.walkTo(person, {.point = {6, 0, 0}});
    CHECK(stage.run(20) < 4 && stage.reached(person));

    stage.world.get<Transform>(door).position.z = 0; // fechou
    stage.run(1, [] {});
    stage.walkers.walkTo(person, {.point = {-6, 0, 0}});
    CHECK(stage.run(30) > 8 && stage.reached(person));

    stage.walkers.walkTo(person, {.point = {6, 0, 0}});
    stage.run(1, [] {});
    stage.world.destroy(door); // abriu enquanto ele dava a volta
    CHECK(stage.run(30) < 5 && stage.reached(person));

    // Uma caixa pesada cai no caminho e fica: ele dá a volta sem empurrar.
    const Entity crate = stage.block({3, 2, 0}, {1.5f, 1.5f, 1.5f}, "dynamic");
    stage.run(2.5f, [] {});
    const Vec3 rest = stage.at(crate);
    stage.walkers.walkTo(person, {.point = {-6, 0, 0}});
    CHECK(stage.run(20) < 5 && stage.reached(person) && length(stage.at(crate) - rest) < 0.05f);
}

// Todas as formas de corpo aparecem no mapa, deslocadas, giradas ou com malha própria.
void shapes() {
    World world;
    const auto mesh = [](StringId) { // um telhado de duas águas, aberto embaixo, de 1 de largura
        MeshData data;
        for (const Vec3 at : {Vec3{-0.5f, 0, -0.5f}, {-0.5f, 0, 0.5f}, {0, 0.5f, -0.5f}, {0, 0.5f, 0.5f}, {0.5f, 0, -0.5f}, {0.5f, 0, 0.5f}})
            data.vertices.push_back({.position = at});
        data.indices = {0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4};
        return data;
    };
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate, mesh);
    const auto add = [&](Transform place, const Body& body) {
        const Entity entity = world.create();
        world.add<Transform>(entity, place);
        world.add<Body>(entity, body);
        world.add<Model>(entity).asset = StringId("telhado");
        return entity;
    };
    add({.position = {0, -0.5f, 0}, .scale = {60, 1, 60}}, {});
    add({.position = {-20, 0, 0}, .scale = {2, 2, 2}}, {.shape = StringId("cylinder"), .size = {1, 2, 1}, .offset = {0, 1, 1}}); // em z = 2
    add({.position = {-10, 1, 0}}, {.shape = StringId("sphere"), .size = {2, 2, 2}});
    add({.position = {0, 1, 0}}, {.shape = StringId("capsule"), .size = {1, 3, 1}});
    add({.position = {10, 0, 0}, .scale = {8, 2, 8}}, {.shape = StringId("model")}); // telhado suave: dá para subir
    add({.position = {20, 1, 0}, .scale = {2, 2, 2}}, {.trigger = true});
    physics.refresh();
    WalkMap map({}, obstaclesOf(physics));
    const auto heightAt = [&](float x, float z) {
        const auto cell = map.locate({x, 1.2f, z});
        return cell && length(map.center(*cell) * Vec3{1, 0, 1} - Vec3{x, 0, z}) < 0.3f ? cell->floor->height : -1;
    };
    CHECK(heightAt(-20, 2) != 0 && std::abs(heightAt(-20, -1)) < 0.01f);
    CHECK(heightAt(-10, 0) != 0 && heightAt(0, 0) != 0);
    CHECK(std::abs(heightAt(10, 0) - 1) < 0.1f && std::abs(heightAt(8, 0) - 0.5f) < 0.1f);
    CHECK(std::abs(heightAt(20, 0)) < 0.01f);
}

// Uma porta estreita, com gente indo e vindo: ninguém fica preso.
void crowdedDoor() {
    Stage stage;
    stage.block({0, -0.5f, 0}, {60, 1, 60});
    stage.block({0, 1.5f, -10.8f}, {1, 3, 20});
    stage.block({0, 1.5f, 10.8f}, {1, 3, 20});
    std::vector<Entity> people;
    std::vector<Vec3> goals;
    for (int i = 0; i < 20; ++i) {
        const float side = i % 2 ? 1.0f : -1.0f;
        const Vec3 place{side * (5 + static_cast<float>(i / 2 % 3) * 1.5f), 0, static_cast<float>(i / 6) * 2 - 3};
        people.push_back(stage.person(place));
        goals.push_back(place * Vec3{-1, 0, 1});
        stage.walkers.walkTo(people.back(), {.point = goals.back()});
    }
    const float time = stage.run(60);
    int there = 0;
    for (size_t i = 0; i < people.size(); ++i) there += stage.reached(people[i]) && stage.away(people[i], goals[i]) < 2.6f;
    if (there < 20 || time > 40) std::printf("%d de 20 em %.1f s\n", there, time);
    CHECK(there == 20 && time < 40);
}

// Todos para o mesmo ponto: param em volta, sem se empurrar para sempre.
void samePlace() {
    Stage stage;
    stage.block({0, -0.5f, 0}, {60, 1, 60});
    std::vector<Entity> people;
    for (int i = 0; i < 8; ++i) {
        const float angle = static_cast<float>(i) * 0.785f;
        people.push_back(stage.person({std::cos(angle) * 10, 0, std::sin(angle) * 10}));
        stage.walkers.walkTo(people.back(), {.point = {}});
    }
    const float time = stage.run(30);
    int there = 0;
    for (const Entity person : people) there += stage.away(person, {}) < 4;
    if (there < 8 || time > 15) std::printf("juntos: %d de 8 em %.1f s, mais perto %.2f\n", there, time, stage.closest);
    CHECK(there == 8 && time < 15 && stage.closest > 0.85f);
}

// Muita gente em um lugar grande. Com qualquer argumento, mostra quanto demorou.
void many(bool report) {
    Stage stage;
    stage.block({0, -0.5f, 0}, {200, 1, 200});
    for (int i = 0; i < 300; ++i) {
        const float x = static_cast<float>(i * 37 % 190) - 95, z = static_cast<float>(i * 71 % 189) - 94;
        stage.block({x, 1, z}, {static_cast<float>(1 + i % 4), 2, static_cast<float>(1 + i % 3)});
    }
    std::vector<Entity> people;
    std::vector<bool> possible;
    stage.physics.refresh();
    for (int i = 0; i < 100; ++i) {
        const float x = static_cast<float>(i * 53 % 180) - 90, z = static_cast<float>(i * 97 % 181) - 90;
        people.push_back(stage.person({x, 2, z}, 6));
        const Vec3 goal{-x * 0.5f, 0, -z * 0.5f};
        possible.push_back(stage.walkers.findPath({x, 2, z}, goal, {}).complete);
        stage.walkers.walkTo(people.back(), {.point = goal});
    }
    const auto start = std::chrono::steady_clock::now();
    const float time = stage.run(60);
    const double spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto there = std::ranges::count_if(people, [&](Entity person) { return stage.reached(person); });
    if (report) std::printf("%d de 100 em %.1f s; %.3f ms por passo com a física, pior de Walkers %.2f ms\n", static_cast<int>(there), time, spent / (time / kStep), stage.slowest);
    // Desiste só quem começou em cima de um bloco ou tem o destino dentro de um; quem cai na beirada pode mudar de lado.
    int wrong = 0;
    for (size_t i = 0; i < people.size(); ++i) wrong += stage.reached(people[i]) != possible[i];
    CHECK(there > 80 && wrong <= 2);
}

} // namespace

int main(int argc, char**) {
    aroundWall();
    following();
    changingWorld();
    shapes();
    crowdedDoor();
    samePlace();
    many(argc > 1);
    return testResult();
}
