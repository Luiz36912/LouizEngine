#include "rig_camera.h"

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace eng {
namespace {
constexpr float kTurn = 2 * std::numbers::pi_v<float>;
const StringId kFollow("follow");
const StringId kFirst("first");
const StringId kFixed("fixed");
const StringId kFlat("flat");
constexpr float kReached = 3; // exp(-3) = 5%: o que falta ao fim do atraso pedido
} // namespace

void RigCamera::update(Window& window, const Input& input, const InputMap& actions, const CameraRig& rig, bool captured,
                       float seconds, const World& world, Entity vehicle, const LookTaste& taste) {
    if (!applied_ || applied_->yaw != rig.yaw) look_.yaw = radians(rig.yaw);
    const bool eased = applied_ && (rig.behind || applied_->behind); // às costas de alguém, a inclinação muda aos poucos: ver place()
    if (!applied_ || (applied_->pitch != rig.pitch && !eased)) look_.pitch = radians(rig.pitch);
    if (!applied_ || applied_->distance != rig.distance) distance_ = rig.distance;
    applied_ = rig;

    const float highest = std::clamp(rig.maxPitch, -89.0f, 89.0f);
    const float lowest = std::clamp(rig.minPitch, -89.0f, highest);
    const float yawBefore = look_.yaw, pitchBefore = look_.pitch;
    elapsed_ = seconds;
    if (rig.turn && rig.mode != kFixed && rig.mode != kFlat) {
        look_.update(window, input, actions, seconds, radians(lowest), radians(highest), captured, taste);
    } else {
        window.captureMouse(captured);
        const float steepest = radians(rig.mode == kFlat ? 90.0f : 89.0f);
        look_.pitch = std::clamp(look_.pitch, -steepest, steepest);
    }
    sinceLook_ = look_.yaw != yawBefore || look_.pitch != pitchBefore ? 0 : sinceLook_ + seconds;
    if (rig.mode != kFixed && rig.mode != kFlat && rig.target.empty()) alignWith(world, vehicle, rig, seconds);
    if (input.wheel != 0) {
        const float nearest = std::max(rig.minDistance, 0.5f);
        distance_ = std::clamp(distance_ * std::pow(0.88f, input.wheel), nearest, std::max(rig.maxDistance, nearest));
    }
    heading_ = rig.mode == kFixed ? camera_.yaw : look_.yaw;
}

// Em primeira pessoa, a cabeça gira com o veículo. Em volta, a câmera vai para trás dele quando ele anda.
void RigCamera::alignWith(const World& world, Entity vehicle, const CameraRig& rig, float seconds) {
    constexpr float kPatience = 1.5f; // segundos sem mexer na câmera
    constexpr float kRate = 2.5f;     // por segundo
    constexpr float kMoving = 2;      // unidades por segundo
    if (!world.alive(vehicle) || seconds <= 0) {
        vehicle_ = {};
        return;
    }
    const Transform place = worldTransform(world, vehicle);
    const Vec3 forward = rotate(place.rotation, {0, 0, -1});
    const float yaw = std::atan2(-forward.x, -forward.z);
    if (vehicle != vehicle_) {
        sinceLook_ = kPatience;
        if (rig.mode == kFirst) look_.yaw = yaw;
    } else if (rig.mode == kFirst) {
        look_.yaw += std::remainder(yaw - vehicleYaw_, kTurn);
    } else if (const Vec3 moved = place.position - vehiclePosition_; dot(moved, forward) > kMoving * seconds && sinceLook_ >= kPatience) {
        look_.yaw += std::remainder(yaw - look_.yaw, kTurn) * (1 - std::exp(-kRate * seconds));
    }
    vehicle_ = vehicle;
    vehicleYaw_ = yaw;
    vehiclePosition_ = place.position;
}

Entity RigCamera::target(const CameraRig& rig, World& world, Entity player) {
    if (rig.target.empty()) return player;
    const auto matches = [&](Entity entity) {
        const Name* name = world.alive(entity) ? world.find<Name>(entity) : nullptr;
        return name && name->value == rig.target && world.has<Transform>(entity);
    };
    if (matches(target_)) return target_;
    target_ = {};
    world.each<const Name>([&](Entity entity, const Name&) {
        if (matches(entity) && entity.index < target_.index) target_ = entity;
    });
    return target_;
}

// Sem perspectiva, a câmera não se aproxima por causa de paredes: ela sempre vê o plano do alvo.
void RigCamera::placeFlat(const CameraRig& rig, float aspect) {
    const Vec3 wanted = focus_ + Vec3{0, rig.height, 0};
    const bool far = !center_ || length(wanted - *center_) > distance_ * 2; // renasceu ou trocou de alvo
    center_ = far || !(rig.delay > 0) ? wanted : *center_ + (wanted - *center_) * (1 - std::exp(-kReached * elapsed_ / rig.delay));

    Vec3 center = *center_;
    const Vec3 right = camera_.right(), up = cross(right, camera_.forward());
    const auto limit = [&](float& value, float low, float high, float acrossX, float acrossY) {
        if (!(high > low)) return;
        const float half = (std::abs(acrossX) * aspect + std::abs(acrossY)) * distance_ * 0.5f;
        value = high - low <= half * 2 ? (low + high) * 0.5f : std::clamp(value, low + half, high - half);
    };
    limit(center.x, rig.low.x, rig.high.x, right.x, up.x);
    limit(center.y, rig.low.y, rig.high.y, right.y, up.y);
    limit(center.z, rig.low.z, rig.high.z, right.z, up.z);
    camera_ = Camera::flat(center, distance_, camera_.yaw, camera_.pitch);
}

void RigCamera::place(const CameraRig& rig, World& world, Entity player, const PhysicsWorld& physics, Entity vehicle, float aspect) {
    constexpr float kMargin = 0.4f; // entre a câmera e a parede
    constexpr float kTight = 0.2f; // e quando a pessoa está de costas para ela: a câmera chega bem perto, mas não atravessa
    const Entity seen = target(rig, world, player);
    const bool found = world.alive(seen) && world.has<Transform>(seen);
    if (rig.mode != kFlat) {
        center_.reset();
        if (camera_.isFlat()) camera_ = {.position = camera_.watched(), .yaw = camera_.yaw, .pitch = camera_.pitch};
    }
    const Shape asked{distance_, rig.side, rig.height, rig.fieldOfView};
    const bool follows = rig.mode == kFollow, before = std::exchange(followed_, follows); // vinda de outro jeito, começa já no lugar
    const float reach = follows && before && rig.delay > 0 ? 1 - std::exp(-kReached * elapsed_ / rig.delay) : 1;
    const auto approach = [&](float& value, float goal) { value += (goal - value) * reach; };
    approach(shape_.distance, asked.distance);
    approach(shape_.side, asked.side);
    approach(shape_.height, asked.height);
    approach(shape_.fieldOfView, asked.fieldOfView);
    if (rig.behind && follows && found) {
        const Vec3 forward = rotate(worldTransform(world, seen).rotation, {0, 0, -1});
        look_.yaw += std::remainder(std::atan2(-forward.x, -forward.z) - look_.yaw, kTurn) * reach;
        look_.pitch += (radians(std::clamp(rig.pitch, -89.0f, 89.0f)) - look_.pitch) * reach;
    }
    camera_.fovY = radians(std::clamp(shape_.fieldOfView, 1.0f, 150.0f));
    camera_.nearPlane = std::clamp(rig.nearCut, 0.02f, 100.0f);
    if (rig.mode == kFixed) {
        if (!found) return; // fica onde estava
        const Transform at = worldTransform(world, seen);
        const Vec3 forward = rotate(at.rotation, {0, 0, -1});
        camera_.position = at.position;
        camera_.yaw = std::atan2(-forward.x, -forward.z);
        camera_.pitch = std::asin(std::clamp(forward.y, -1.0f, 1.0f));
        listener_ = at.position;
        return;
    }
    if (found) focus_ = worldTransform(world, seen).position;
    listener_ = focus_;
    camera_.yaw = look_.yaw;
    camera_.pitch = look_.pitch;
    if (rig.mode == kFlat) return placeFlat(rig, aspect);
    Vec3 head = focus_ + Vec3{0, shape_.height, 0};
    camera_.position = head;
    if (rig.mode == kFirst) return;
    // Um alvo sem corpo, como um ponto que anda à frente da pessoa: quem não pode tapar a câmera é ela.
    const bool solid = seen == player || (found && (world.has<Body>(seen) || world.has<Character>(seen)));
    const Entity ignored = !solid ? player : seen == player && world.alive(vehicle) ? vehicle : seen;
    if (shape_.side != 0) { // sobre o ombro, sem passar para dentro da parede
        const Vec3 way = camera_.right() * (shape_.side < 0 ? -1.0f : 1.0f);
        const float side = std::abs(shape_.side);
        const auto wall = physics.raycast(head, way * (side + kMargin), ignored);
        head = head + way * (wall ? std::clamp(wall->distance - kMargin, 0.0f, side) : side);
    }
    const Vec3 back = -camera_.forward();
    const auto wall = physics.raycast(head, back * (shape_.distance + kMargin), ignored);
    float away = shape_.distance;
    if (wall) away = std::max(wall->distance - kMargin, std::clamp(wall->distance - kTight, 0.0f, 0.5f));
    if (rig.room > 0) {
        const Vec3 up = cross(camera_.right(), camera_.forward());
        for (const float sign : {1.0f, -1.0f}) {
            const Vec3 way = up * sign;
            const auto lid = physics.raycast(head, way * rig.room, ignored);
            const Vec3 from = head + way * (lid ? std::max(lid->distance - 0.05f, 0.0f) : rig.room);
            if (const auto hit = physics.raycast(from, back * away, ignored)) away = std::min(away, std::max(hit->distance - kTight, 0.3f));
        }
    }
    camera_.position = head + back * away;
}

} // namespace eng
