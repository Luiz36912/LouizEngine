#include "vehicles.h"

#include <engine/core/log.h>
#include <engine/scene/components.h>

#include <Jolt/Physics/Vehicle/MotorcycleController.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace eng {
namespace {

constexpr float kMaxRpm = 6000;
constexpr float kSteerRate = 3.5f;  // de 0 a 1, por segundo
constexpr float kCenterRate = 6;    // de volta
constexpr float kStandstill = 0.5f; // abaixo disto está parado
constexpr float kCoast = 0.06f;     // do freio, sem acelerar
constexpr float kOmegaToRpm = 60 / (2 * std::numbers::pi_v<float>);

float approach(float from, float to, float step) { return from + std::clamp(to - from, -step, step); }

// O lugar de uma roda até o veículo. Na tela, Transform mostra a roda girando: vale o que WheelPose guarda.
std::optional<WheelPlace> placeOf(const World& world, Entity entity, const Wheel& wheel, Entity& vehicle) {
    const Transform* own = world.find<Transform>(entity);
    if (!own) return std::nullopt;
    const WheelPose* pose = world.find<WheelPose>(entity);
    Vec3 position = pose && pose->placed && pose->shown == own->position ? pose->rest : own->position;
    for (const Parent* parent = world.find<Parent>(entity); parent; parent = world.find<Parent>(parent->entity)) {
        const Transform* above = world.find<Transform>(parent->entity);
        const Vec3 scaled = above ? position * above->scale : position;
        if (world.has<Vehicle>(parent->entity)) {
            vehicle = parent->entity;
            return WheelPlace{entity, wheel, scaled};
        }
        position = above ? above->position + rotate(above->rotation, scaled) : scaled;
    }
    return std::nullopt;
}

void sortWheels(std::vector<WheelPlace>& wheels) {
    std::ranges::sort(wheels, [](const WheelPlace& a, const WheelPlace& b) {
        if (std::abs(a.position.z - b.position.z) > 0.2f) return a.position.z < b.position.z;
        if (a.position.x != b.position.x) return a.position.x < b.position.x;
        return a.entity.index < b.entity.index;
    });
    if (wheels.size() > kMaxWheels) wheels.resize(kMaxWheels);
}

bool sameWheels(const std::vector<WheelPlace>& a, const std::vector<WheelPlace>& b) {
    return std::ranges::equal(a, b, [](const WheelPlace& x, const WheelPlace& y) {
        return x.wheel == y.wheel && length(x.position - y.position) < 1e-3f;
    });
}

} // namespace

std::vector<WheelPlace> wheelsOf(World& world, Entity vehicle) {
    std::vector<WheelPlace> result;
    world.each<const Wheel>([&](Entity entity, const Wheel& wheel) {
        Entity owner;
        const auto place = placeOf(world, entity, wheel, owner);
        if (place && owner == vehicle) result.push_back(*place);
    });
    sortWheels(result);
    return result;
}

class Vehicles::Tires final : public JPH::BodyFilter {
public:
    Tires(const BodyTable& bodies, const PassRules& rules, Entity vehicle, JPH::BodyID own)
        : bodies_(bodies), rules_(rules), vehicle_(vehicle), own_(own), tester(kMoving) {
        tester.SetEmbedded(); // quem o destrói é este objeto
        tester.SetBodyFilter(this);
    }
    bool ShouldCollide(const JPH::BodyID& body) const override { return body != own_; }
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        if (body.IsSensor()) return false;
        const BodyRecord* other = bodies_.of(body);
        const BodyRecord* mine = bodies_.find(vehicle_);
        return !other || !mine || !rules_.passes(*mine, *other);
    }

private:
    const BodyTable& bodies_;
    const PassRules& rules_;
    Entity vehicle_;
    JPH::BodyID own_;

public:
    JPH::VehicleCollisionTesterCastCylinder tester;
};

Vehicles::Vehicles(World& world, const BodyTable& bodies, const PassRules& rules, JPH::PhysicsSystem& system)
    : world_(world), bodies_(bodies), rules_(rules), system_(system) {}

Vehicles::~Vehicles() {
    for (auto& [index, car] : cars_) drop(car);
}

void Vehicles::synchronize(Entity only) {
    ++stamp_;
    for (auto& [index, wheels] : wheels_) wheels.clear();
    bool any = false;
    world_.each<const Vehicle>([&](Entity entity, const Vehicle&) { any = any || only == Entity{} || entity == only; });
    if (any) {
        world_.each<const Wheel>([&](Entity entity, const Wheel& wheel) {
            Entity vehicle;
            const auto place = placeOf(world_, entity, wheel, vehicle);
            if (place && (only == Entity{} || vehicle == only)) wheels_[vehicle.index].push_back(*place);
        });
        world_.each<const Vehicle>([&](Entity entity, const Vehicle& vehicle) {
            if (only == Entity{} || entity == only) update(entity, vehicle);
        });
    }
    std::erase_if(cars_, [&](auto& entry) {
        if (entry.second.seen == stamp_) return false;
        drop(entry.second);
        wheels_.erase(entry.first);
        return true;
    });
}

void Vehicles::update(Entity entity, const Vehicle& vehicle) {
    Car& car = cars_[entity.index];
    if (car.entity != entity) {
        drop(car);
        car = {};
        car.entity = entity;
    }
    car.seen = stamp_;
    std::vector<WheelPlace>& wheels = wheels_[entity.index];
    sortWheels(wheels);
    const BodyRecord* record = bodies_.find(entity);
    if (!record || !record->dynamic || wheels.empty()) return drop(car);
    if (car.constraint && car.body == record->id && car.spec == vehicle && sameWheels(car.wheels, wheels)) return;
    drop(car);
    car.spec = vehicle;
    car.wheels = wheels;
    build(car, *record);
}

void Vehicles::build(Car& car, const BodyRecord& record) {
    const Vehicle& spec = car.spec;
    const float gravity = std::max(system_.GetGravity().Length(), 0.1f);
    car.body = record.id;
    car.mass = record.mass;
    const auto count = static_cast<float>(car.wheels.size());
    float radius = 0; // das que têm motor
    int driven = 0, fixed = 0;
    for (const WheelPlace& place : car.wheels) {
        if (place.wheel.steer == 0) ++fixed;
        if (!place.wheel.drive) continue;
        ++driven;
        radius += std::max(place.wheel.radius, 0.05f);
    }
    radius = driven > 0 ? radius / static_cast<float>(driven) : 0.4f;

    JPH::VehicleConstraintSettings settings;
    settings.mForward = {0, 0, -1};
    settings.mMaxPitchRollAngle = radians(std::clamp(spec.maxTilt, 5.0f, 180.0f));
    float highest = 0; // aderência
    for (const WheelPlace& place : car.wheels) {
        const Wheel& wheel = place.wheel;
        auto* tire = new JPH::WheelSettingsWV();
        tire->mRadius = std::max(wheel.radius, 0.05f);
        tire->mWidth = std::max(spec.leans ? 0.05f : wheel.width, 0.02f); // um pneu largo não deixaria a moto se inclinar
        // Com o veículo parado, a mola fica no meio do curso e a roda, onde foi desenhada.
        const float travel = std::max(wheel.suspension, 0.02f);
        const float load = car.mass * gravity / count;
        tire->mSuspensionMinLength = 0.05f;
        tire->mSuspensionMaxLength = 0.05f + travel;
        tire->mPosition = toJolt(place.position + Vec3{0, 0.05f + travel * 0.5f, 0});
        const float stiffness = load / (travel * 0.5f);
        const float damping = 2 * 0.5f * std::sqrt(stiffness * car.mass / count);
        tire->mSuspensionSpring = {JPH::ESpringMode::StiffnessAndDamping, stiffness, damping};
        tire->mWheelForward = settings.mForward;
        tire->mMaxSteerAngle = radians(std::clamp(wheel.steer, -80.0f, 80.0f));
        tire->mInertia = 20 * tire->mRadius * tire->mRadius * 0.5f;
        const float brake = car.mass * std::max(spec.brakes, 0.0f) * tire->mRadius;
        tire->mMaxBrakeTorque = brake / count;
        const bool hand = fixed == 0 || wheel.steer == 0; // o freio de mão segura as que não viram
        tire->mMaxHandBrakeTorque = hand ? brake * 1.5f / static_cast<float>(std::max(fixed, 1)) : 0;
        const float grip = std::max(wheel.grip, 0.0f);
        highest = std::max(highest, grip);
        // Pela Jolt, um pneu que não desliza nada não segura nada: o carro tremeria e desceria ladeiras aos poucos.
        tire->mLongitudinalFriction.mPoints[0].mY = 1;
        tire->mLateralFriction.mPoints[0].mY = 1;
        for (auto& point : tire->mLongitudinalFriction.mPoints) point.mY *= grip;
        for (auto& point : tire->mLateralFriction.mPoints) point.mY *= grip;
        settings.mWheels.push_back(tire);
    }

    // Uma marcha só: a força é a mesma até perto da velocidade máxima.
    JPH::Ref<JPH::WheeledVehicleControllerSettings> controller =
        spec.leans ? new JPH::MotorcycleControllerSettings() : new JPH::WheeledVehicleControllerSettings();
    const float top = std::max(spec.topSpeed, 0.5f);
    const float ratio = kMaxRpm / (top / radius * kOmegaToRpm);
    controller->mEngine.mMinRPM = 0;
    controller->mEngine.mMaxRPM = kMaxRpm;
    controller->mEngine.mMaxTorque = car.mass * std::max(spec.acceleration, 0.0f) * radius / ratio;
    controller->mEngine.mInertia = 0.02f;
    controller->mEngine.mNormalizedTorque.Clear();
    for (const auto& [rpm, torque] : {std::pair{0.0f, 1.0f}, {0.85f, 1.0f}, {1.0f, 0.2f}})
        controller->mEngine.mNormalizedTorque.AddPoint(rpm, torque);
    controller->mTransmission.mMode = JPH::ETransmissionMode::Manual;
    controller->mTransmission.mGearRatios = {1.0f};
    controller->mTransmission.mReverseGearRatios = {-top / std::clamp(spec.reverseSpeed, 0.5f, top)};
    controller->mTransmission.mClutchStrength = std::max(controller->mEngine.mMaxTorque * 0.2f, 1.0f);
    for (size_t i = 0; i < car.wheels.size(); ++i) {
        const auto pairs = [&](size_t at) {
            return at < car.wheels.size() && std::abs(car.wheels[at].position.z - car.wheels[i].position.z) < 0.2f;
        };
        const bool two = pairs(i + 1);
        const bool left = car.wheels[i].wheel.drive;
        const bool right = two && car.wheels[i + 1].wheel.drive;
        if (two && !spec.leans)
            settings.mAntiRollBars.push_back({static_cast<int>(i), static_cast<int>(i + 1), car.mass * gravity / count});
        if (left || right) {
            JPH::VehicleDifferentialSettings axle;
            axle.mLeftWheel = left ? static_cast<int>(i) : -1;
            axle.mRightWheel = right ? static_cast<int>(i + 1) : -1;
            axle.mDifferentialRatio = ratio;
            axle.mEngineTorqueRatio = static_cast<float>(left + right) / static_cast<float>(driven);
            controller->mDifferentials.push_back(axle);
        }
        if (two) ++i;
    }
    if (spec.leans) {
        auto& bike = static_cast<JPH::MotorcycleControllerSettings&>(*controller);
        bike.mLeanSpringConstant = car.mass * 60;
        bike.mLeanSpringDamping = car.mass * 12;
    }
    settings.mController = controller;

    {
        const JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), car.body);
        car.constraint = new JPH::VehicleConstraint(lock.GetBody(), settings);
    }
    car.tires = std::make_unique<Tires>(bodies_, rules_, car.entity, car.body);
    car.constraint->SetVehicleCollisionTester(&car.tires->tester);
    system_.AddConstraint(car.constraint);
    system_.AddStepListener(car.constraint);
}

void Vehicles::drop(Car& car) {
    if (!car.constraint) return;
    system_.RemoveStepListener(car.constraint);
    system_.RemoveConstraint(car.constraint);
    car.constraint = nullptr;
    car.tires.reset();
}

void Vehicles::release(JPH::BodyID body) {
    for (auto& [index, car] : cars_)
        if (car.constraint && car.body == body) drop(car);
}

Vehicles::Car* Vehicles::find(Entity vehicle) { return const_cast<Car*>(std::as_const(*this).find(vehicle)); }
const Vehicles::Car* Vehicles::find(Entity vehicle) const {
    const auto found = cars_.find(vehicle.index);
    return found != cars_.end() && found->second.entity == vehicle ? &found->second : nullptr;
}

void Vehicles::beforeStep(float seconds) {
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    for (auto& [index, car] : cars_) {
        if (!car.constraint) continue;
        const Pedals& pedals = car.pedals;
        const float gas = pedals.parked ? 0 : std::clamp(pedals.gas, -1.0f, 1.0f);
        const float wanted = pedals.parked ? 0 : std::clamp(pedals.steer, -1.0f, 1.0f);
        const bool toCenter = std::abs(wanted) < std::abs(car.steer) || wanted * car.steer < 0;
        car.steer = approach(car.steer, wanted, (toCenter ? kCenterRate : kSteerRate) * seconds);

        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(car.body, position, rotation);
        const float speed = bodies.GetLinearVelocity(car.body).Dot(rotation * JPH::Vec3(0, 0, -1));

        // Depressa, as rodas viram menos: o suficiente para a curva mais fechada que os pneus aguentam.
        float widest = 0, grip = 0, front = 0, back = 0;
        for (const WheelPlace& place : car.wheels) {
            widest = std::max(widest, radians(std::abs(place.wheel.steer)));
            grip = std::max(grip, place.wheel.grip);
            front = std::min(front, place.position.z);
            back = std::max(back, place.position.z);
        }
        const bool hand = !pedals.parked && pedals.handbrake; // com ele a pessoa quer derrapar
        const float sideways = grip * (hand ? 0.9f : 0.55f) * system_.GetGravity().Length();
        const float useful = std::atan((back - front + 0.1f) * sideways / std::max(speed * speed, 1.0f));
        const float part = widest > 0 ? std::min(useful / widest, 1.0f) : 0;

        auto& controller = static_cast<JPH::WheeledVehicleController&>(*car.constraint->GetController());
        float forward = 0;
        float brake = 0;
        int gear = 0;
        if (pedals.parked) brake = 1;
        else if (gas > 0 && speed < -kStandstill) brake = gas;
        else if (gas < 0 && speed > kStandstill) brake = -gas;
        else if (gas != 0) {
            gear = gas > 0 ? 1 : -1;
            forward = gas > 0 ? gas : -gas * std::clamp(car.spec.reverseSpeed / std::max(car.spec.topSpeed, 0.5f), 0.0f, 1.0f);
        } else {
            brake = std::abs(speed) < kStandstill ? 1 : kCoast;
        }
        if (car.spec.acceleration <= 0) gear = 0, forward = 0;
        if (car.spec.acceleration <= 0 && pedals.parked) brake = 0; // um reboque vai com quem o puxa
        controller.GetTransmission().Set(gear, gear ? 1.0f : 0.0f);
        controller.SetDriverInput(forward, car.steer * part, brake, hand ? 1.0f : 0.0f);
        constexpr float kSteps = 64; // muda pouco, para não ocupar a rede
        car.driving = {std::round(car.steer * part * kSteps) / kSteps, std::round(gas * kSteps) / kSteps,
                       hand || (gas != 0 && brake > 0)};
        if (gas != 0 || std::abs(car.steer) > 0.01f) bodies.ActivateBody(car.body); // parado, dorme
    }
}

void Vehicles::setPedals(Entity vehicle, const Pedals& pedals) {
    if (Car* car = find(vehicle)) {
        car->pedals = pedals;
        return;
    }
    if (!world_.has<Vehicle>(vehicle)) return; // criado agora: o corpo vem no próximo passo
    Car& car = cars_[vehicle.index];
    drop(car);
    car = {};
    car.entity = vehicle;
    car.pedals = pedals;
}

const Pedals* Vehicles::pedals(Entity vehicle) const {
    const Car* car = find(vehicle);
    return car ? &car->pedals : nullptr;
}

Driving Vehicles::driving(Entity vehicle) const {
    const Car* car = find(vehicle);
    return car && car->constraint ? car->driving : Driving{};
}

std::optional<VehicleState> Vehicles::state(Entity vehicle) const {
    const Car* car = find(vehicle);
    if (!car || !car->constraint) return std::nullopt;
    const JPH::BodyInterface& bodies = system_.GetBodyInterface();
    VehicleState result;
    JPH::RVec3 position;
    JPH::Quat rotation;
    bodies.GetPositionAndRotation(car->body, position, rotation);
    JPH::Vec3 linear, angular;
    bodies.GetLinearAndAngularVelocity(car->body, linear, angular);
    result.position = fromJolt(JPH::Vec3(position));
    result.rotation = fromJolt(rotation);
    result.velocity = fromJolt(linear);
    result.spin = fromJolt(angular);
    result.steer = car->steer;
    result.rpm = static_cast<const JPH::WheeledVehicleController&>(*car->constraint->GetController()).GetEngine().GetCurrentRPM();
    for (const JPH::Wheel* wheel : car->constraint->GetWheels()) result.wheels.push_back(wheel->GetAngularVelocity());
    return result;
}

void Vehicles::setState(Entity vehicle, const VehicleState& state) {
    Car* car = find(vehicle);
    if (!car || !car->constraint) return;
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    bodies.SetPositionAndRotation(car->body, toJolt(state.position), toJolt(state.rotation).Normalized(), JPH::EActivation::Activate);
    bodies.SetLinearAndAngularVelocity(car->body, toJolt(state.velocity), toJolt(state.spin));
    car->steer = state.steer;
    static_cast<JPH::WheeledVehicleController&>(*car->constraint->GetController()).GetEngine().SetCurrentRPM(state.rpm);
    JPH::Wheels& wheels = car->constraint->GetWheels();
    for (size_t i = 0; i < std::min(wheels.size(), state.wheels.size()); ++i) wheels[i]->SetAngularVelocity(state.wheels[i]);
}

} // namespace eng
