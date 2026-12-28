#pragma once
#include "bodies.h"
#include "jolt.h"

#include <engine/physics/vehicle.h>

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace eng {

// Se dois corpos se atravessam apesar de se tocarem, como uma pessoa e o carro que a empurra.
class PassRules {
public:
    virtual ~PassRules() = default;
    virtual bool passes(const BodyRecord& a, const BodyRecord& b) const = 0;
};

// Mantém rodas, motor e direção de cada corpo com Vehicle.
class Vehicles {
public:
    Vehicles(World& world, const BodyTable& bodies, const PassRules& rules, JPH::PhysicsSystem& system);
    ~Vehicles();
    Vehicles(const Vehicles&) = delete;
    Vehicles& operator=(const Vehicles&) = delete;

    // Depois dos corpos. only: se vier, só este, como na previsão do cliente.
    void synchronize(Entity only = {});
    void release(JPH::BodyID body); // antes de o corpo ser destruído
    void beforeStep(float seconds); // aplica os pedais

    void setPedals(Entity vehicle, const Pedals& pedals);
    const Pedals* pedals(Entity vehicle) const;
    Driving driving(Entity vehicle) const;
    std::optional<VehicleState> state(Entity vehicle) const;
    void setState(Entity vehicle, const VehicleState& state);

private:
    class Tires; // o que as rodas tocam

    struct Car {
        Entity entity;
        JPH::BodyID body;
        Vehicle spec;
        std::vector<WheelPlace> wheels;
        std::unique_ptr<Tires> tires;
        JPH::Ref<JPH::VehicleConstraint> constraint;
        Pedals pedals;
        Driving driving;
        float steer = 0;
        float mass = 0;
        uint32_t seen = 0;
    };

    Car* find(Entity vehicle);
    const Car* find(Entity vehicle) const;
    void update(Entity entity, const Vehicle& vehicle);
    void build(Car& car, const BodyRecord& record);
    void drop(Car& car);

    World& world_;
    const BodyTable& bodies_;
    const PassRules& rules_;
    JPH::PhysicsSystem& system_;
    std::map<uint32_t, Car> cars_; // por Entity::index; em ordem, para repetir igual
    std::map<uint32_t, std::vector<WheelPlace>> wheels_; // de cada veículo, neste passo
    uint32_t stamp_ = 0;
};

} // namespace eng
