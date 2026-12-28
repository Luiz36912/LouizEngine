#include <play/ropes.h>

#include <engine/physics/joint.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>

namespace eng {
namespace {

constexpr int kPieces = 12;

Quat facing(Vec3 direction) { // de +Y até ela
    const Vec3 axis = cross({0, 1, 0}, direction);
    const float amount = length(axis);
    if (amount < 1e-5f) return {};
    return axisAngle(axis * (1 / amount), std::atan2(amount, direction.y));
}

} // namespace

std::vector<Instance> ropes(World& world) {
    std::vector<Instance> result;
    world.each<const Joint, const Transform>([&](Entity entity, const Joint& joint, const Transform&) {
        if (joint.type != StringId("rope") || joint.width <= 0) return;
        const Entity other = findOther(world, entity, joint);
        if (other == Entity{} && (!joint.other.empty() || joint.target)) return; // não chegou ou não existe
        const Transform own = worldTransform(world, entity);
        const Transform base = other != Entity{} ? worldTransform(world, other) : Transform{};
        const Vec3 a = own.position + rotate(own.rotation, joint.anchor * own.scale);
        const Vec3 b = base.position + rotate(base.rotation, joint.otherAnchor * base.scale);
        const float distance = length(b - a);
        const float slack = joint.spring > 0 ? 0 : std::max(joint.max - distance, 0.0f);
        const float sag = std::sqrt(0.375f * slack * distance + 0.25f * slack * slack);
        const int pieces = sag > 0.02f ? kPieces : 1;
        const auto at = [&](int i) {
            const float t = static_cast<float>(i) / static_cast<float>(pieces);
            return blend(a, b, t) - Vec3{0, 4 * sag * t * (1 - t), 0};
        };
        for (int i = 0; i < pieces; ++i) {
            const Vec3 from = at(i), to = at(i + 1);
            const float size = length(to - from);
            if (size < 1e-4f) continue;
            result.push_back({.position = (from + to) * 0.5f,
                              .color = Color8{joint.color.r, joint.color.g, joint.color.b}.packed(),
                              .rotation = facing((to - from) * (1 / size)),
                              .scale = {joint.width, size + joint.width * 0.3f, joint.width}});
        }
    });
    return result;
}

} // namespace eng
