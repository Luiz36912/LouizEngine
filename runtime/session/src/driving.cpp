#include "driving.h"

#include <engine/scene/fields.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace eng {

Pedals pedalsOf(const PlayerInput& input, uint32_t handbrake) {
    if (!input.seated) return {.gas = 0, .steer = 0, .handbrake = false, .parked = false}; // de antes de sentar
    return {std::clamp(input.z, -1.0f, 1.0f), std::clamp(input.x, -1.0f, 1.0f), (input.actions & handbrake) != 0, false};
}

void write(ByteWriter& out, const VehicleState& state) {
    fields::write(out, state.position);
    fields::write(out, state.rotation);
    fields::write(out, state.velocity);
    fields::write(out, state.spin);
    out.f32(state.steer);
    out.f32(state.rpm);
    const size_t count = std::min(state.wheels.size(), kMaxWheels);
    out.u8(static_cast<uint8_t>(count));
    for (size_t i = 0; i < count; ++i) out.f32(state.wheels[i]);
}

VehicleState readVehicle(ByteReader& in) {
    VehicleState state;
    fields::read(in, state.position);
    fields::read(in, state.rotation);
    fields::read(in, state.velocity);
    fields::read(in, state.spin);
    state.steer = in.f32();
    state.rpm = in.f32();
    state.wheels.resize(std::min<size_t>(in.u8(), kMaxWheels));
    for (float& wheel : state.wheels) wheel = in.f32();
    return state;
}

void poseWheels(World& world, const PhysicsWorld& physics, Vec3 viewer, float seconds) {
    constexpr float kDetail = 80; // mais longe, não acompanham o relevo
    constexpr float kJump = 5;    // deslocamento por quadro que não é movimento
    constexpr float kSettle = 25; // por segundo
    std::vector<Entity> fresh;
    world.each<const Wheel, const Transform>([&](Entity entity, const Wheel&, const Transform&) {
        if (!world.has<WheelPose>(entity) && world.has<Parent>(entity)) fresh.push_back(entity);
    });
    for (const Entity entity : fresh) world.add<WheelPose>(entity);

    world.each<const Wheel, WheelPose, Transform, const Parent>(
        [&](Entity, const Wheel& wheel, WheelPose& pose, Transform& transform, const Parent& parent) {
            if (!pose.placed || transform.position != pose.shown) { // recém-chegada, ou o servidor a moveu
                pose.rest = transform.position;
                pose.restRotation = transform.rotation;
            }
            Entity vehicle = parent.entity;
            while (!world.has<Vehicle>(vehicle)) {
                const Parent* above = world.find<Parent>(vehicle);
                if (!above) return;
                vehicle = above->entity;
            }
            const Driving* driving = world.find<Driving>(vehicle);
            const Transform base = worldTransform(world, parent.entity);
            const Vec3 center = base.position + rotate(base.rotation, pose.rest * base.scale);
            const float steer = -radians(wheel.steer) * (driving ? driving->steer : 0);
            const Quat turned = axisAngle({0, 1, 0}, steer);
            const Vec3 moved = center - pose.last;
            if (pose.placed && length(moved) < kJump) {
                const float along = dot(moved, rotate(base.rotation, rotate(turned, {0, 0, -1})));
                pose.angle = std::fmod(pose.angle + along / std::max(wheel.radius, 0.05f), 2 * std::numbers::pi_v<float>);
            }

            const float half = std::max(wheel.suspension, 0.02f) * 0.5f;
            float height = 0;
            if (length(center - viewer) < kDetail) {
                const Vec3 up = rotate(base.rotation, {0, 1, 0});
                const float reach = half * 2 + wheel.radius;
                const auto ground = physics.raycast(center + up * half, up * -reach, vehicle);
                height = ground ? std::min(half - ground->distance + wheel.radius, half) : -half;
            }
            pose.height = pose.placed ? pose.height + (height - pose.height) * (1 - std::exp(-kSettle * seconds)) : height;
            pose.last = center;
            pose.placed = true;
            transform.position = pose.rest + Vec3{0, pose.height / std::max(base.scale.y, 1e-3f), 0};
            transform.rotation = normalize(turned * axisAngle({1, 0, 0}, -pose.angle) * pose.restRotation);
            pose.shown = transform.position;
        });
}

} // namespace eng
