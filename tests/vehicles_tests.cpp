#include "check.h"

#include <engine/physics/physics_world.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;

Entity block(World& world, Vec3 position, Vec3 size, const char* motion = "static", float mass = 0, Vec3 turn = {}) {
    const Entity entity = world.create();
    world.add<Transform>(entity, {.position = position, .rotation = fromEuler(turn)});
    Body body;
    body.motion = StringId(motion);
    body.size = size;
    body.mass = mass;
    world.add<Body>(entity, body);
    return entity;
}

Entity addCar(World& world, Vec3 position, bool bike = false) {
    const Entity car = block(world, position, bike ? Vec3{0.4f, 0.8f, 2} : Vec3{2, 0.8f, 4}, "dynamic", bike ? 250.0f : 1200.0f);
    world.add<Vehicle>(car).leans = bike;
    for (const float z : {-1.3f, 1.3f})
        for (const float x : {-0.95f, 0.95f}) {
            if (bike && x < 0) continue;
            const Entity wheel = world.create();
            world.add<Transform>(wheel, {.position = {bike ? 0 : x, -0.4f, bike ? z * 0.7f : z}});
            Wheel& shape = world.add<Wheel>(wheel);
            shape.steer = z < 0 ? 35.0f : 0.0f;
            shape.drive = z > 0;
            setParent(world, wheel, car);
        }
    return car;
}

struct Road {
    World world;
    PhysicsWorld physics;
    Entity car;

    explicit Road(bool bike = false, PhysicsWorld::Mode mode = PhysicsWorld::Mode::Simulate) : physics(world, mode) {
        block(world, {0, -0.5f, 0}, {600, 1, 600});
        car = addCar(world, {0, 0.8f, 0}, bike);
        physics.step(kStep);
    }
    const Transform& place() { return world.get<Transform>(car); }
    Vec3 front() { return rotate(place().rotation, {0, 0, -1}); }
    float speed() { return dot(physics.velocity(car), front()); }
    void run(float seconds, Pedals pedals) {
        physics.drive(car, pedals);
        for (float t = 0; t < seconds; t += kStep) physics.step(kStep);
    }
};

void driving(bool print) {
    Road road;
    road.run(2, {});
    CHECK(std::abs(road.place().position.y - 0.8f) < 0.05f); // as rodas ficam onde foram desenhadas
    CHECK(length(road.place().position - Vec3{0, 0.8f, 0}) < 0.1f && road.physics.activeCount() == 0);

    road.run(1, {1, 0, false, false});
    const float after1 = road.speed();
    road.run(7, {1, 0, false, false});
    const float top = road.speed();
    if (print) std::printf("1 s: %.1f; 8 s: %.1f; x %.2f\n", static_cast<double>(after1), static_cast<double>(top), static_cast<double>(road.place().position.x));
    CHECK(after1 > 6 && after1 < 9.5f);
    CHECK(top > 24 && top < 29);
    CHECK(road.place().position.z < -100 && std::abs(road.place().position.x) < 0.1f);

    float seconds = 0;
    for (; road.speed() > 0.6f && seconds < 10; seconds += kStep) road.run(kStep * 0.5f, {-1, 0, false, false}); // para trás, freia
    if (print) std::printf("freou em %.2f s\n", static_cast<double>(seconds));
    CHECK(seconds > 1 && seconds < 3);
    road.run(4, {-1, 0, false, false});
    if (print) std::printf("ré: %.1f\n", static_cast<double>(road.speed()));
    CHECK(road.speed() < -6 && road.speed() > -10.5f);
    road.run(4, {});
    CHECK(std::abs(road.speed()) < 0.1f);
}

void steering(bool print) {
    for (const float side : {1.0f, -1.0f}) {
        Road road;
        road.run(1.2f, {1, 0, false, false});
        const float before = road.front().x;
        road.run(1, {0.4f, side, false, false});
        CHECK((road.front().x - before) * side > 0.3f); // positivo vira para a direita
        float tilt = 1;
        for (int i = 0; i < 300; ++i) {
            road.run(kStep * 0.5f, {1, side, false, false});
            tilt = std::min(tilt, rotate(road.place().rotation, {0, 1, 0}).y);
        }
        if (print) std::printf("curva: %.1f, inclinou %.2f\n", static_cast<double>(road.speed()), static_cast<double>(tilt));
        CHECK(tilt > 0.98f && road.speed() > 24); // nem capota nem derrapa
    }
    Road road(true); // uma moto fica em pé e se inclina para dentro
    road.run(3, {0.6f, 0, false, false});
    CHECK(rotate(road.place().rotation, {0, 1, 0}).y > 0.99f && road.speed() > 8);
    road.run(1, {0.3f, 0.5f, false, false});
    const Vec3 right = rotate(road.place().rotation, {1, 0, 0});
    if (print) std::printf("moto: %.1f, lado %.2f\n", static_cast<double>(road.speed()), static_cast<double>(right.y));
    CHECK(right.y < -0.05f);
    road.run(4, {0, 0, false, false});
    CHECK(rotate(road.place().rotation, {0, 1, 0}).y > 0.9f);
}

void world3d(bool print) {
    Road road;
    // Sobe uma rampa e fica parado nela, freado.
    block(road.world, {0, 0, -30}, {8, 1, 30}, "static", 0, {15, 0, 0});
    road.run(3.2f, {0.8f, 0, false, false});
    road.run(3, {});
    const Vec3 held = road.place().position;
    road.run(5, {});
    if (print) std::printf("rampa: y %.2f, escorregou %.3f\n", static_cast<double>(held.y), static_cast<double>(length(road.place().position - held)));
    CHECK(held.y > 1.5f && length(road.place().position - held) < 0.1f);

    // Empurra uma caixa leve sem parar e bate em uma parede.
    Road street;
    const Entity crate = block(street.world, {0, 0.5f, -15}, {1, 1, 1}, "dynamic", 60);
    block(street.world, {0, 2, -60}, {20, 4, 1});
    street.run(2.5f, {1, 0, false, false});
    CHECK(street.world.get<Transform>(crate).position.z < -17 && street.speed() > 10);
    street.run(4, {1, 0, false, false});
    CHECK(street.place().position.z > -58 && std::abs(street.speed()) < 1);

    // Uma pessoa não segura o carro: é ela que sai da frente.
    Road plaza;
    const Entity person = plaza.world.create();
    plaza.world.add<Transform>(person, {.position = {0.2f, 1.02f, -12}});
    const Character character;
    plaza.world.add<Character>(person, character);
    plaza.world.add<Body>(person, bodyFor(character, {1, 1, 1}));
    CharacterState state{plaza.world.get<Transform>(person).position, {}, true, {}};
    plaza.physics.drive(plaza.car, {1, 0, false, false});
    for (int i = 0; i < 150; ++i) {
        plaza.physics.step(kStep);
        state = plaza.physics.moveCharacter(person, {character.radius, character.height}, state, {}, kStep);
        plaza.world.get<Transform>(person).position = state.position;
    }
    CHECK(plaza.speed() > 12 && plaza.place().position.z < -20);
    CHECK(length(state.position - Vec3{0.2f, 1.02f, -12}) > 0.5f);
    CHECK(!plaza.physics.takeContacts().empty());
    CHECK(plaza.physics.fits({}, {20, 1.1f, 0}) && !plaza.physics.fits({}, plaza.place().position));
}

// Um reboque sem motor segue o carro.
void trailer() {
    Road road;
    const Entity cart = block(road.world, {0, 0.8f, 4.5f}, {2, 0.8f, 3}, "dynamic", 500);
    road.world.add<Vehicle>(cart).acceleration = 0;
    for (const float x : {-0.95f, 0.95f}) {
        const Entity wheel = road.world.create();
        road.world.add<Transform>(wheel, {.position = {x, -0.4f, 0.3f}});
        road.world.add<Wheel>(wheel);
        setParent(road.world, wheel, cart);
    }
    Joint& hitch = road.world.add<Joint>(cart);
    hitch.type = StringId("ball");
    hitch.anchor = {0, 0, -2};
    hitch.with = road.car;
    road.run(4, {0.8f, 0, false, false});
    road.run(3, {0.4f, 0.5f, false, false});
    const float apart = length(road.place().position - road.world.get<Transform>(cart).position);
    CHECK(road.speed() > 6 && apart > 3.8f && apart < 4.6f);
    const Vec3 way = rotate(road.world.get<Transform>(cart).rotation, {0, 0, -1});
    CHECK(dot(way, road.front()) > 0.8f);
    road.run(3, {});
    CHECK(std::abs(road.speed()) < 0.1f);
}

// No cliente, um veículo previsto anda como o do servidor a partir do mesmo estado.
void prediction(bool print) {
    Road server;
    Road client(false, PhysicsWorld::Mode::Follow);
    const float height = client.place().position.y;
    for (int i = 0; i < 30; ++i) client.physics.step(kStep);
    CHECK(client.place().position.y == height && !client.physics.vehicleState(client.car)); // quem move é a rede
    client.physics.predict(client.car);
    const auto press = [](int i) { return Pedals{i % 200 < 150 ? 1.0f : -0.5f, std::sin(static_cast<float>(i) * 0.03f), false, false}; };
    float worst = 0;
    std::vector<VehicleState> states{*server.physics.vehicleState(server.car)};
    for (int i = 0; i < 600; ++i) {
        server.physics.drive(server.car, press(i));
        server.physics.step(kStep);
        states.push_back(*server.physics.vehicleState(server.car));
        if (i % 2 || i < 12) continue;
        client.physics.setVehicleState(client.car, states[static_cast<size_t>(i - 9)]); // 10 passos atrás
        for (int k = i - 9; k <= i; ++k) {
            client.physics.drive(client.car, press(k));
            client.physics.step(kStep);
            client.physics.advance(kStep);
        }
        const VehicleState guess = *client.physics.vehicleState(client.car);
        worst = std::max(worst, length(guess.position - states.back().position));
    }
    if (print) std::printf("previsão: pior erro %.4f\n", static_cast<double>(worst));
    CHECK(worst < 0.05f);
    CHECK(client.place().position.y == height); // quem usa a previsão é que mostra
    client.physics.predict({});
    client.physics.step(kStep);
    CHECK(!client.physics.vehicleState(client.car));
}

} // namespace

int main(int argc, char**) {
    const bool print = argc > 1;
    driving(print);
    steering(print);
    world3d(print);
    trailer();
    prediction(print);
    return testResult();
}
