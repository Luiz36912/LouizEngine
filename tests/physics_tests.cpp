#include "check.h"

#include <engine/physics/physics_world.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;

Entity add(World& world, Transform transform, Body body) {
    const Entity entity = world.create();
    world.add<Transform>(entity, transform);
    world.add<Body>(entity, body);
    return entity;
}
Entity addFloor(World& world) { return add(world, {.position = {0, -0.5f, 0}, .rotation = {}, .scale = {100, 1, 100}}, {}); }
Body body(const char* motion, const char* shape = "box") {
    Body result;
    result.motion = StringId(motion);
    result.shape = StringId(shape);
    return result;
}
void run(PhysicsWorld& physics, float seconds) {
    for (float t = 0; t < seconds; t += kStep) physics.step(kStep);
}

void fallingAndSleeping() {
    World world;
    const Entity floor = addFloor(world);
    std::vector<Entity> stack;
    for (int i = 0; i < 5; ++i)
        stack.push_back(add(world, {.position = {0, 1 + 1.5f * static_cast<float>(i), 0}}, body("dynamic")));
    const Entity ball = add(world, {.position = {5, 4, 0}}, body("dynamic", "sphere"));
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    run(physics, 5);
    for (int i = 0; i < 5; ++i) { // empilhados; a Jolt tolera 0,02 de penetração por contato
        const float expected = 0.5f + static_cast<float>(i);
        CHECK(std::abs(world.get<Transform>(stack[static_cast<size_t>(i)]).position.y - expected) < 0.03f * static_cast<float>(i + 1));
    }
    CHECK(std::abs(world.get<Transform>(ball).position.y - 0.5f) < 0.05f);
    CHECK(physics.activeCount() == 0); // parados não custam

    bool hit = false;
    for (const Contact& contact : physics.takeContacts())
        hit |= (contact.a == ball || contact.b == ball) && (contact.a == floor || contact.b == floor) && contact.speed > 5;
    CHECK(hit);

    physics.addImpulse(ball, {200, 0, 0});
    physics.step(kStep);
    CHECK(physics.velocity(ball).x > 1);

    world.get<Transform>(stack[4]).position = {20, 3, 0}; // teleporte
    run(physics, 3);
    const Vec3 moved = world.get<Transform>(stack[4]).position;
    CHECK(std::abs(moved.x - 20) < 0.1f && std::abs(moved.y - 0.5f) < 0.05f);

    world.destroy(ball);
    world.remove<Body>(stack[0]);
    physics.step(kStep);
    CHECK(physics.bodyCount() == 5); // chão e 4 cubos
}

void kinematicAndHierarchy() {
    World world;
    addFloor(world);
    const Entity lift = add(world, {.position = {0, 0.5f, 0}, .rotation = {}, .scale = {4, 1, 4}}, body("kinematic"));
    const Entity cargo = add(world, {.position = {0, 1.5f, 0}}, body("dynamic"));
    const Entity parent = world.create();
    world.add<Transform>(parent, {.position = {10, 0, 0}, .rotation = fromEuler({0, 90, 0}), .scale = {2, 2, 2}});
    const Entity wall = add(world, {.position = {0, 1, 2}}, {});
    setParent(world, wall, parent);

    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    for (int i = 0; i < 120; ++i) {
        world.get<Transform>(lift).position.y += 0.05f;
        physics.step(kStep);
    }
    run(physics, 1);
    CHECK(std::abs(world.get<Transform>(cargo).position.y - 7.5f) < 0.1f); // subiu junto e parou

    // A parede filha está em (14, 2, 0) com lado 2.
    const auto hit = physics.raycast({20, 2, 0}, {-10, 0, 0});
    CHECK(hit && hit->entity == wall && std::abs(hit->position.x - 15) < 0.01f);
    CHECK(hit && std::abs(hit->distance - 5) < 0.01f && hit->normal.x > 0.99f);
    CHECK(!physics.raycast({20, 2, 0}, {-10, 0, 0}, wall));
    CHECK(!physics.raycast({20, 50, 0}, {-10, 0, 0}));
}

void triggers() {
    World world;
    Body zone;
    zone.trigger = true;
    const Entity area = add(world, {.position = {0, 2, 0}, .rotation = {}, .scale = {2, 2, 2}}, zone);
    const Entity faller = add(world, {.position = {0, 6, 0}}, body("dynamic"));
    const Entity walker = add(world, {.position = {-5, 2, 0}}, body("kinematic", "capsule"));
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    bool fell = false, walked = false;
    for (int i = 0; i < 120; ++i) {
        world.get<Transform>(walker).position.x += 0.05f;
        physics.step(kStep);
        for (const Contact& contact : physics.takeContacts()) {
            const Entity other = contact.a == area ? contact.b : contact.a;
            fell |= contact.trigger && other == faller;
            walked |= contact.trigger && other == walker;
        }
    }
    CHECK(fell && walked);
    CHECK(world.get<Transform>(faller).position.y < 0); // atravessou
}

void models() {
    const auto cube = [](StringId) { return makeCube(); };
    World world;
    Body mesh = body("static", "model");
    const Entity floor = add(world, {.position = {0, -5, 0}, .rotation = {}, .scale = {50, 10, 50}}, mesh);
    world.add<Model>(floor);
    mesh.motion = StringId("dynamic");
    const Entity box = add(world, {.position = {0, 3, 0}, .rotation = {}, .scale = {1, 2, 1}}, mesh);
    world.add<Model>(box);
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate, cube);
    run(physics, 3);
    CHECK(std::abs(world.get<Transform>(box).position.y - 1) < 0.05f);
}

// Uma malha só para a colisão, e corpos que barram só quem anda ou só os raios.
void separateCollision() {
    World world;
    addFloor(world);
    Body wall = body("static", "model");
    wall.mesh = StringId("lisa");
    wall.stops = StringId("bodies");
    const Entity clip = add(world, {.position = {0, 2, -3}, .rotation = {}, .scale = {6, 4, 1}}, wall);
    Body detailed = body("static");
    detailed.stops = StringId("rays");
    const Entity seen = add(world, {.position = {0, 2, -6}, .rotation = {}, .scale = {6, 4, 1}}, detailed);
    std::vector<StringId> asked;
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate, [&](StringId asset) {
        asked.push_back(asset);
        return makeCube();
    });
    const Entity ball = add(world, {.position = {0, 0.5f, -6}}, body("dynamic", "sphere"));
    run(physics, 0.5f);
    CHECK(asked.size() == 1 && asked[0] == StringId("lisa"));
    const auto hit = physics.raycast({0, 1, 0}, {0, 0, -20});
    CHECK(hit && hit->entity == seen && std::abs(hit->position.z + 5.5f) < 0.01f); // passou pela que só barra quem anda
    CHECK(std::abs(world.get<Transform>(ball).position.z + 6) < 0.05f);             // não foi empurrada para fora da outra
    CharacterState state{.position = {0, 1.02f, 0}};
    for (int i = 0; i < 180; ++i) state = physics.moveCharacter({}, {}, state, {{0, 0, -4}, 0}, kStep);
    CHECK(state.position.z < -1.8f && state.position.z > -2.2f);
    CHECK(physics.fits({}, {0, 1.02f, -9}) && !physics.fits({}, {0, 1.02f, -2.2f})); // por dentro, a malha é oca: só as faces barram
    world.get<Body>(clip).stops = StringId("nada");
    physics.step(kStep);
    CHECK(physics.bodyCount() == 3);
}

// Dados ruins viram aviso no log, nunca queda.
void invalidBodies() {
    World world;
    const Entity parent = world.create();
    Body negative;
    negative.size = {-1, 1, 1};
    Body heavy = body("dynamic");
    heavy.mass = -5;
    add(world, {}, negative);
    add(world, {}, heavy);
    add(world, {}, body("voador"));
    add(world, {}, body("static", "estrela"));
    add(world, {}, body("static", "model"));
    setParent(world, add(world, {}, body("dynamic")), parent);
    const Entity fixed = add(world, {}, negative);
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    physics.step(kStep);
    CHECK(physics.bodyCount() == 0);
    world.get<Body>(fixed).size = {1, 1, 1}; // corrigido durante o jogo
    physics.step(kStep);
    CHECK(physics.bodyCount() == 1);
}

struct Walker {
    World world;
    Entity floor = addFloor(world);
    PhysicsWorld physics{world, PhysicsWorld::Mode::Follow};
    CharacterState state{.position = {0, 1.02f, 0}};

    void walk(Vec3 velocity, float seconds, float jump = 0) {
        physics.step(kStep);
        for (float t = 0; t < seconds; t += kStep) state = physics.moveCharacter({}, {}, state, {velocity, jump}, kStep);
    }
};

void characterMovement() {
    Walker w;
    add(w.world, {.position = {8, 2, 0}, .rotation = {}, .scale = {1, 4, 20}}, {});        // parede
    add(w.world, {.position = {0, 0.15f, -4}, .rotation = {}, .scale = {4, 0.3f, 4}}, {}); // degrau
    w.walk({}, 0.5f);
    CHECK(w.state.grounded && std::abs(w.state.position.y - 1) < 0.05f);

    w.walk({10, 0, 0}, 0.5f);
    CHECK(std::abs(w.state.position.x - 5) < 0.2f);
    w.walk({10, 0, 3}, 1);
    CHECK(std::abs(w.state.position.x - 7) < 0.1f); // parou na parede (7,5 menos o raio)...
    CHECK(std::abs(w.state.position.z - 3) < 0.2f); // ...e deslizou por ela

    w.state = {.position = {0, 1.02f, 0}};
    w.walk({0, 0, -5}, 0.8f);
    CHECK(w.state.grounded && std::abs(w.state.position.y - 1.3f) < 0.06f); // subiu o degrau
    CHECK(w.state.position.z < -3.2f); // a subida atrasa um pouco
}

// Quem sobe uma escada empurrando também contra a parede ao lado sobe do mesmo jeito, só mais devagar.
void characterStairsByWall() {
    for (const float side : {0.0f, 3.0f, 5.0f, 9.0f}) {
        Walker w;
        for (int i = 0; i < 8; ++i) add(w.world, {.position = {2 + 0.4f * static_cast<float>(i) + 5, 0.1f * static_cast<float>(i + 1), 0}, .rotation = {}, .scale = {10, 0.2f * static_cast<float>(i + 1), 6}}, {});
        add(w.world, {.position = {5, 3, 3.5f}, .rotation = {}, .scale = {20, 6, 1}}, {});
        w.state.position.z = 2.4f;
        w.walk({}, 0.2f);
        w.walk({5, 0, side}, 3);
        CHECK(w.state.grounded && std::abs(w.state.position.y - 2.6f) < 0.06f);
        CHECK(std::abs(w.state.position.z - (side > 0 ? 2.48f : 2.4f)) < 0.04f);
    }
}

void characterJump() {
    Walker w;
    w.walk({}, 0.2f);
    float top = 0;
    int airborne = 0;
    w.walk({}, kStep * 0.5f, 10);
    CHECK(!w.state.grounded);
    for (int i = 0; i < 120 && !w.state.grounded; ++i, ++airborne) {
        w.walk({}, kStep * 0.5f, 10); // manter o botão não pula de novo no ar
        top = std::max(top, w.state.position.y);
    }
    CHECK(top > 2.7f && top < 3.2f);            // v² / 2g = 2 acima do chão
    CHECK(airborne > 40 && airborne < 55);      // 2v / g = 0,8 s

    add(w.world, {.position = {0, 3, 0}, .rotation = {}, .scale = {4, 1, 4}}, {}); // teto a 2,5
    w.walk({}, 0.2f);
    w.walk({}, kStep * 0.5f, 10);
    for (int i = 0; i < 20; ++i) w.walk({}, kStep * 0.5f);
    CHECK(w.state.position.y < 1.52f);
    CHECK(w.state.grounded); // caiu logo, sem ficar preso no teto
}

void characterSlopes() {
    for (const float angle : {30.0f, 65.0f}) {
        Walker w;
        add(w.world, {.position = {0, 0, 0}, .rotation = fromEuler({0, 0, angle}), .scale = {40, 1, 10}}, {});
        const float s = std::sin(radians(angle)), c = std::cos(radians(angle));
        w.state.position = {5 * c - 1.2f * s, 5 * s + 1.2f * c + 0.6f, 0}; // acima da rampa
        w.walk({}, 0.5f);
        const float before = w.state.position.y;
        w.walk({}, 1);
        if (angle < 50) CHECK(w.state.grounded && std::abs(w.state.position.y - before) < 0.02f); // firme
        else CHECK(w.state.position.y < before - 1);                                              // escorrega
    }
}

void characterPushesAndRides() {
    World world;
    addFloor(world);
    const Entity crate = add(world, {.position = {3, 0.5f, 0}}, body("dynamic"));
    const Entity lift = add(world, {.position = {0, 0.1f, 20}, .rotation = {}, .scale = {6, 0.2f, 6}}, body("kinematic"));
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    physics.step(kStep);
    CharacterState pusher{.position = {0, 1.02f, 0}};
    CharacterState rider{.position = {0, 1.22f, 20}};
    for (int i = 0; i < 60; ++i) {
        pusher = physics.moveCharacter({}, {}, pusher, {{6, 0, 0}}, kStep);
        rider = physics.moveCharacter({}, {}, rider, {}, kStep);
        Transform& platform = world.get<Transform>(lift);
        platform.position = platform.position + Vec3{0.05f, 0.03f, 0};
        physics.step(kStep);
        rider.position = physics.carried({.position = rider.position}, rider.ride).position;
    }
    CHECK(world.get<Transform>(crate).position.x > 4);
    CHECK(rider.grounded && rider.ride.platform == lift);
    CHECK(length(rider.position - world.get<Transform>(lift).position - Vec3{-0.05f, 1.1f, 0}) < 0.002f); // caiu nela já em movimento

    // Pular leva o impulso da plataforma; no ar, ela não o leva mais.
    rider = physics.moveCharacter({}, {}, rider, {{}, 10}, kStep);
    CHECK(!rider.grounded && rider.ride.platform == Entity{} && std::abs(rider.velocity.y - 11.8f) < 0.1f);
}

// Um personagem barra o outro, a não ser que um dos dois os atravesse; e o que uma pessoa não vê não a barra.
void ghostsAndSight() {
    enum class Case { Solid, OwnGhost, OtherGhost, Unseen };
    for (const Case which : {Case::Solid, Case::OwnGhost, Case::OtherGhost, Case::Unseen}) {
        World world;
        addFloor(world);
        const Entity self = add(world, {.position = {0, 1.02f, 0}}, body("kinematic", "capsule"));
        const Entity other = add(world, {.position = {3, 1.02f, 0}}, body("kinematic", "capsule"));
        world.add<Character>(self, {.ghost = which == Case::OwnGhost});
        world.add<Character>(other, {.ghost = which == Case::OtherGhost});
        PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
        if (which == Case::Unseen) physics.setSight([&](Entity person, Entity body) { return person != self || body != other; });
        physics.step(kStep);
        CharacterState state{.position = {0, 1.02f, 0}};
        for (int i = 0; i < 60; ++i) state = physics.moveCharacter(self, {}, state, {{6, 0, 0}}, kStep);
        CHECK(which == Case::Solid ? state.position.x < 2.5f : state.position.x > 5.5f);
        const auto hit = physics.raycast({0, 1.02f, 0}, {6, 0, 0}, self);
        CHECK((hit && hit->entity == other) == (which != Case::Unseen)); // os raios ainda acham quem se atravessa
    }
}

// A previsão do cliente depende disto.
void repeatable() {
    const auto play = [] {
        Walker w;
        add(w.world, {.position = {3, 0.5f, 1}, .rotation = fromEuler({0, 30, 0}), .scale = {2, 1, 2}}, {});
        for (int i = 0; i < 200; ++i) {
            const float a = static_cast<float>(i) * 0.05f;
            w.state = w.physics.moveCharacter({}, {}, w.state, {{8 * std::cos(a), 0, 8 * std::sin(a)}, i % 50 ? 0.0f : 10.0f}, kStep);
        }
        return w.state;
    };
    const CharacterState a = play(), b = play();
    CHECK(a.position == b.position && a.velocity == b.velocity);
}

} // namespace

int main() {
    fallingAndSleeping();
    kinematicAndHierarchy();
    triggers();
    models();
    separateCollision();
    invalidBodies();
    characterMovement();
    characterStairsByWall();
    characterJump();
    characterSlopes();
    characterPushesAndRides();
    ghostsAndSight();
    repeatable();
    return testResult();
}
