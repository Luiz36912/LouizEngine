#include "check.h"

#include <engine/physics/physics_world.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;

struct Room {
    World world;
    PhysicsWorld physics{world, PhysicsWorld::Mode::Simulate};

    Entity block(Vec3 position, Vec3 size, const char* motion = "dynamic", float mass = 0) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position});
        Body body;
        body.motion = StringId(motion);
        body.size = size;
        body.mass = mass;
        world.add<Body>(entity, body);
        return entity;
    }
    Joint& join(Entity entity, const char* type, Entity other = {}) {
        Joint& joint = world.add<Joint>(entity);
        joint.type = StringId(type);
        joint.with = other;
        return joint;
    }
    void run(float seconds) {
        for (float t = 0; t < seconds; t += kStep) physics.step(kStep);
    }
    Vec3 at(Entity entity) { return world.get<Transform>(entity).position; }
    float angle(Entity entity) { return physics.jointPosition(entity).value_or(999); }
};

void doors() {
    Room room;
    const Entity door = room.block({1, 2, 0}, {2, 3, 0.2f}, "dynamic", 40);
    Joint& hinge = room.join(door, "hinge");
    hinge.anchor = {-1, 0, 0};
    hinge.min = -10;
    hinge.max = 90;
    room.run(0.5f);
    CHECK(std::abs(room.at(door).y - 2) < 0.01f && std::abs(room.angle(door)) < 0.5f); // não cai nem gira
    room.physics.addImpulse(door, {0, 0, -200});
    room.run(0.2f);
    CHECK(room.angle(door) > 5); // gira em torno da beirada, no sentido de axis
    CHECK(std::abs(length(room.at(door) - Vec3{0, 2, 0}) - 1) < 0.02f);
    for (int i = 0; i < 20; ++i) {
        room.physics.addImpulse(door, rotate(room.world.get<Transform>(door).rotation, {0, 0, -100}));
        room.run(0.05f);
        CHECK(room.angle(door) < 93);
    }

    // O motor leva até onde se pede. O zero continua o mesmo depois de mudar os campos ou refazer o corpo.
    hinge.motor = StringId("position");
    hinge.goal = 45;
    room.run(2);
    CHECK(std::abs(room.angle(door) - 45) < 1);
    room.world.get<Body>(door).mass = 60;
    room.world.get<Joint>(door).goal = 0;
    room.run(2);
    CHECK(std::abs(room.angle(door)) < 1 && std::abs(room.at(door).x - 1) < 0.02f);

    room.world.get<Joint>(door).motor = StringId("speed");
    room.world.get<Joint>(door).min = room.world.get<Joint>(door).max = 0;
    room.world.get<Joint>(door).goal = 90; // por segundo
    room.run(1);
    CHECK(std::abs(room.angle(door) - 90) < 4);

    room.world.remove<Joint>(door);
    room.run(1);
    CHECK(room.at(door).y < 0);
}

void slidersAndRopes() {
    Room room;
    const Entity gate = room.block({0, 2, 0}, {2, 2, 0.2f});
    Joint& rail = room.join(gate, "slider");
    rail.axis = {0, 1, 0};
    rail.min = 0;
    rail.max = 3;
    rail.motor = StringId("position");
    rail.goal = 2.5f;
    room.run(3);
    CHECK(std::abs(room.at(gate).y - 4.5f) < 0.1f);
    room.world.get<Joint>(gate).motor = StringId("off");
    room.run(2);
    CHECK(std::abs(room.at(gate).y - 2) < 0.05f && std::abs(room.at(gate).x) < 0.01f);

    // Uma carga pendurada balança e nunca passa do comprimento.
    const Entity load = room.block({14, 10, 0}, {1, 1, 1});
    Joint& rope = room.join(load, "rope");
    rope.otherAnchor = {10, 10, 0};
    float longest = 0, lowest = 10;
    for (int i = 0; i < 180; ++i) {
        room.physics.step(kStep);
        longest = std::max(longest, length(room.at(load) - Vec3{10, 10, 0}));
        lowest = std::min(lowest, room.at(load).y);
    }
    CHECK(longest < 4.1f && std::abs(lowest - 6) < 0.2f);
    room.world.get<Joint>(load).max = 2; // o guincho sobe
    room.run(3);
    CHECK(room.angle(load) < 2.1f);

    const Entity elastic = room.block({30, 10, 0}, {1, 1, 1});
    Joint& band = room.join(elastic, "rope");
    band.otherAnchor = {30, 12, 0};
    band.spring = 1;
    room.run(0.5f);
    CHECK(room.angle(elastic) > 2.3f); // cede
}

void chains() {
    Room room;
    const Entity ceiling = room.block({0, 20, 0}, {4, 1, 4}, "static");
    room.world.add<Name>(ceiling, {StringId("Teto")});
    const Entity far = room.block({100, 20, 0}, {4, 1, 4}, "static");
    room.world.add<Name>(far, {StringId("Teto")});
    std::vector<Entity> links;
    for (int i = 0; i < 6; ++i) {
        const Entity link = room.block({0, 19 - static_cast<float>(i), 0}, {0.3f, 1, 0.3f});
        Joint& joint = room.join(link, "ball", i ? links.back() : Entity{});
        joint.anchor = {0, 0.5f, 0};
        if (!i) joint.other = StringId("Teto"); // o mais próximo dos dois
        links.push_back(link);
    }
    room.run(0.2f);
    CHECK(room.world.get<Joint>(links[0]).with == ceiling);
    room.physics.addImpulse(links[5], {200, 0, 0});
    for (int i = 0; i < 120; ++i) {
        room.physics.step(kStep);
        for (size_t k = 1; k < links.size(); ++k) {
            const Transform& a = room.world.get<Transform>(links[k - 1]);
            const Transform& b = room.world.get<Transform>(links[k]);
            const Vec3 end = a.position + rotate(a.rotation, {0, -0.5f, 0});
            CHECK(length(end - b.position - rotate(b.rotation, {0, 0.5f, 0})) < 0.1f);
        }
    }

    // Destruir um elo solta os de baixo.
    room.world.destroy(links[2]);
    room.run(1.5f);
    CHECK(room.at(links[1]).y > 15 && room.at(links[3]).y < 10);
    CHECK(!room.world.has<Joint>(links[3]) && room.world.has<Joint>(links[4]));

    // Várias juntas no mesmo corpo, uma em cada filho sem Body.
    const Entity plank = room.block({50, 5, 0}, {4, 0.2f, 1});
    for (const float x : {-2.0f, 2.0f}) {
        const Entity end = room.world.create();
        room.world.add<Transform>(end, {.position = {x, 0, 0}});
        setParent(room.world, end, plank);
        room.join(end, "rope").otherAnchor = {50 + x, 8, 0};
    }
    room.run(3);
    CHECK(std::abs(room.at(plank).y - 5) < 0.1f && std::abs(room.world.get<Transform>(plank).rotation.z) < 0.02f);
}

void breaking() {
    Room room;
    const Entity shelf = room.block({0, 5, 0}, {1, 1, 1}, "dynamic", 10); // 250 N
    room.join(shelf, "fixed").breakForce = 600;
    room.run(1);
    CHECK(std::abs(room.at(shelf).y - 5) < 0.01f && room.physics.takeBroken().empty());
    const Entity rock = room.block({0, 6.5f, 0}, {1, 1, 1}, "dynamic", 60);
    room.run(1);
    CHECK(room.physics.takeBroken() == std::vector{shelf});
    CHECK(!room.world.has<Joint>(shelf) && room.at(shelf).y < 4 && room.at(rock).y < 5);

    // Problemas só geram um aviso.
    const Entity still = room.block({20, 5, 0}, {1, 1, 1}, "static");
    room.join(still, "hinge");
    const Entity lost = room.block({30, 5, 0}, {1, 1, 1});
    room.join(lost, "ball").other = StringId("Ninguém");
    const Entity strange = room.block({40, 5, 0}, {1, 1, 1});
    room.join(strange, "cola");
    room.run(1);
    CHECK(room.at(lost).y < 0 && room.at(strange).y < 0 && !room.physics.jointPosition(still));
    room.world.destroy(lost);
    room.run(0.1f);
}

// Uma esfera com máximo não passa do cone nem gira além da torção; corpos da mesma família se atravessam.
void limitedBalls() {
    World world;
    const auto part = [&](Vec3 position) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position});
        Body body;
        body.motion = StringId("dynamic");
        body.size = {0.2f, 1, 0.2f};
        world.add<Body>(entity, body);
        world.add<Family>(entity, {7});
        return entity;
    };
    const Entity held = part({0, 5, 0}), arm = part({0, 4.4f, 0});
    world.get<Body>(held).motion = StringId("kinematic");
    Joint joint;
    joint.type = StringId("ball");
    joint.anchor = {0, 0.5f, 0};
    joint.axis = {0, -1, 0};
    joint.max = 30;
    joint.twist = 20;
    joint.with = held;
    world.add<Joint>(arm, joint);
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    float widest = 0, most = 0;
    for (int i = 0; i < 180; ++i) {
        if (i % 30 == 0) physics.setVelocity(arm, {i % 60 ? -9.0f : 9.0f, 0, 4});
        physics.step(1.0f / 60);
        const Quat turned = world.get<Transform>(arm).rotation;
        const float cosine = std::clamp(rotate(turned, {0, 1, 0}).y, -1.0f, 1.0f);
        widest = std::max(widest, std::acos(cosine) / radians(1));
        most = std::max(most, 2 * std::atan2(std::abs(turned.y), std::abs(turned.w)) / radians(1));
    }
    CHECK(widest > 20 && widest < 40); // um só passo, nesta velocidade, são quase 20 graus
    CHECK(most < 26);
}

} // namespace

int main() {
    limitedBalls();
    doors();
    slidersAndRopes();
    chains();
    breaking();
    return testResult();
}
