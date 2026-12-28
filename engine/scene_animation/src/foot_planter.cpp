#include <engine/scene_animation/foot_planter.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eng {
namespace {
constexpr float kRate = 14;       // por segundo; suaviza a passagem de um degrau a outro
constexpr float kFlattest = 0.64f; // mais inclinado que isto (50 graus) não é chão
} // namespace

void FootPlanter::update(const Rig& rig, const Feet& feet, const Transform& place, Quat facing, float sole, bool standing,
                         float seconds, const Probe& ground, std::span<Mat3x4> nodes) {
    const std::array<std::optional<Leg>, 2> legs{findLeg(rig, feet.left), findLeg(rig, feet.right)};
    const float size = place.scale.y;
    if (!legs[0] || !legs[1] || !(size > 0) || !(feet.reach > 0)) return;

    const float base = place.position.y + sole * size; // onde a animação pensa que o chão está
    const float smooth = started_ ? 1 - std::exp(-kRate * seconds) : 1;
    started_ = true;
    float lowest = 0;
    for (size_t i = 0; i < 2; ++i) {
        Foot goal;
        if (standing) {
            const Vec3 ankle = column(nodes[legs[i]->foot], 3) * place.scale;
            const Vec3 at = place.position + rotate(place.rotation, ankle);
            const auto hit = ground({at.x, base + feet.reach, at.z}, {0, -2 * feet.reach, 0});
            if (hit && hit->normal.y > kFlattest) goal = {hit->position.y - base, hit->normal};
        }
        Foot& foot = feet_[i];
        foot.raise += (goal.raise - foot.raise) * smooth;
        foot.normal = normalize(blend(foot.normal, goal.normal, smooth));
        lowest = std::min(lowest, goal.raise);
    }
    hips_ += (lowest - hips_) * smooth;
    constexpr float kNothing = 0.002f;
    if (std::abs(feet_[0].raise) < kNothing && std::abs(feet_[1].raise) < kNothing && std::abs(hips_) < kNothing &&
        std::min(feet_[0].normal.y, feet_[1].normal.y) > 0.9999f)
        return;

    const Quat back = inverse(place.rotation);
    const Vec3 up = rotate(back, {0, 1, 0});
    const Vec3 front = rotate(inverse(facing), {0, 0, -1});
    const std::array<Vec3, 2> ankles{column(nodes[legs[0]->foot], 3), column(nodes[legs[1]->foot], 3)};
    for (Mat3x4& node : nodes) {
        node.rows[0].w += up.x * hips_ / size;
        node.rows[1].w += up.y * hips_ / size;
        node.rows[2].w += up.z * hips_ / size;
    }
    for (size_t i = 0; i < 2; ++i)
        bendLeg(rig, nodes, *legs[i], ankles[i] + up * (feet_[i].raise / size), rotationBetween(up, rotate(back, feet_[i].normal)), front);
}

} // namespace eng
