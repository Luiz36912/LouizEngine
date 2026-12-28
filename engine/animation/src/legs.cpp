#include <engine/animation/legs.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace eng {

std::optional<Leg> findLeg(const Rig& rig, StringId foot) {
    const int ankle = foot.empty() ? -1 : rig.findNode(foot);
    const int knee = ankle >= 0 ? rig.nodes[static_cast<size_t>(ankle)].parent : -1;
    const int hip = knee >= 0 ? rig.nodes[static_cast<size_t>(knee)].parent : -1;
    if (hip < 0) return std::nullopt;
    return Leg{static_cast<uint32_t>(hip), static_cast<uint32_t>(knee), static_cast<uint32_t>(ankle)};
}

void moveBranch(const Rig& rig, std::span<Mat3x4> nodes, uint32_t from, Quat turn, Vec3 pivot, Vec3 shift) {
    static thread_local std::vector<bool> inside;
    inside.assign(nodes.size(), false);
    const Mat3x4 move = composeAffine(pivot + shift - rotate(turn, pivot), turn, {1, 1, 1});
    for (size_t i = from; i < nodes.size(); ++i) { // os pais vêm antes na lista
        const int parent = rig.nodes[i].parent;
        inside[i] = i == from || (parent >= 0 && inside[static_cast<size_t>(parent)]);
        if (inside[i]) nodes[i] = move * nodes[i];
    }
}

Quat rotationBetween(Vec3 from, Vec3 to) {
    const float along = dot(from, to);
    if (along < -0.9999f) { // sentidos opostos: qualquer eixo perpendicular serve
        const Vec3 side = std::abs(from.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        return axisAngle(normalize(cross(from, side)), std::numbers::pi_v<float>);
    }
    const Vec3 axis = cross(from, to);
    return normalize(Quat{axis.x, axis.y, axis.z, 1 + along});
}

void bendLeg(const Rig& rig, std::span<Mat3x4> nodes, const Leg& leg, Vec3 goal, Quat turn, Vec3 front) {
    constexpr float kStraight = 0.999f; // esticada por completo, a perna treme
    const Vec3 hip = column(nodes[leg.hip], 3);
    const Vec3 knee = column(nodes[leg.knee], 3);
    const Vec3 ankle = column(nodes[leg.foot], 3);
    const float thigh = length(knee - hip);
    const float shin = length(ankle - knee);
    const Vec3 path = goal - hip;
    if (thigh < 1e-4f || shin < 1e-4f || length(path) < 1e-4f) return;

    const Vec3 way = normalize(path);
    const float reach = std::clamp(length(path), std::abs(thigh - shin) * 1.001f + 1e-4f, (thigh + shin) * kStraight);
    const auto across = [&](Vec3 v) { return v - way * dot(v, way); };
    Vec3 bend = across(knee - hip);
    if (length(bend) < 0.02f * thigh) bend = across(front);
    if (length(bend) < 1e-4f) return;
    const float along = (thigh * thigh - shin * shin + reach * reach) / (2 * reach);
    const float out = std::sqrt(std::max(thigh * thigh - along * along, 0.0f));
    const Vec3 newKnee = hip + way * along + normalize(bend) * out;
    const Vec3 newAnkle = hip + way * reach;

    const Quat first = rotationBetween(normalize(knee - hip), normalize(newKnee - hip));
    moveBranch(rig, nodes, leg.hip, first, hip, {});
    const Vec3 middle = column(nodes[leg.knee], 3);
    const Quat second = rotationBetween(normalize(column(nodes[leg.foot], 3) - middle), normalize(newAnkle - middle));
    moveBranch(rig, nodes, leg.knee, second, middle, {});
    // O pé não acompanha a canela: só se inclina como o chão.
    moveBranch(rig, nodes, leg.foot, turn * inverse(second * first), column(nodes[leg.foot], 3), {});
}

} // namespace eng
