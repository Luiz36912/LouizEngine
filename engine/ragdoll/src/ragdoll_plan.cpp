#include <engine/ragdoll/ragdoll_plan.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eng {
namespace {

constexpr size_t kMostParts = 18;
constexpr float kSmallest = 0.1f; // do tamanho do modelo: abaixo disto, a parte se junta à de que depende, como dedos
constexpr int kSamples = 12;      // por animação

void include(std::optional<Box>& box, Vec3 p) {
    if (!box) box = Box{p, p};
    box->min = {std::min(box->min.x, p.x), std::min(box->min.y, p.y), std::min(box->min.z, p.z)};
    box->max = {std::max(box->max.x, p.x), std::max(box->max.y, p.y), std::max(box->max.z, p.z)};
}

template <class F>
void eachCorner(const Box& box, F&& use) {
    for (int i = 0; i < 8; ++i) use(Vec3{i & 1 ? box.max.x : box.min.x, i & 2 ? box.max.y : box.min.y, i & 4 ? box.max.z : box.min.z});
}

NodePose split(const Mat3x4& m) {
    NodePose pose;
    decompose(m, pose.position, pose.rotation, pose.scale);
    return pose;
}

float angleOf(Quat q) { return 2 * std::acos(std::min(std::abs(q.w), 1.0f)); }

// Quanto turn torce em torno de axis; o resto é inclinação.
float twistOf(Quat turn, Vec3 axis) {
    const float along = dot({turn.x, turn.y, turn.z}, axis);
    const float size = std::hypot(along, turn.w);
    return size < 1e-6f ? 0 : 2 * std::acos(std::min(std::abs(turn.w) / size, 1.0f));
}

} // namespace

void RigBoxes::add(const Rig& rig, std::span<const Vertex> vertices, std::span<const SkinVertex> skin) {
    constexpr uint8_t kOwned = 110; // de 255: quem mais puxa o vértice
    for (size_t i = 0; i < vertices.size() && i < skin.size(); ++i)
        for (size_t k = 0; k < 4; ++k)
            if (skin[i].weights[k] >= kOwned) {
                const Bone& bone = rig.bones[skin[i].bones[k]];
                include(boxes_[bone.node], transformPoint(bone.inverseBind, vertices[i].position));
            }
}

RagdollPlan planRagdoll(const Rig& rig, const RigBoxes& measured) {
    const size_t count = rig.nodes.size();
    std::vector<std::optional<Box>> boxes = measured.boxes();
    Pose pose;
    restPose(rig, pose);
    std::vector<Mat3x4> rest(count);
    placeNodes(rig, pose, rest);
    std::vector<NodePose> places(count);
    for (size_t i = 0; i < count; ++i) places[i] = split(rest[i]);

    std::optional<Box> whole;
    for (size_t i = 0; i < count; ++i)
        if (boxes[i]) eachCorner(*boxes[i], [&](Vec3 p) { include(whole, transformPoint(rest[i], p)); });
    if (!whole) return {};
    const Vec3 extent = whole->max - whole->min;
    const float height = std::max({extent.x, extent.y, extent.z});
    const auto sizeOf = [&](size_t i) {
        const Vec3 size = (boxes[i]->max - boxes[i]->min) * places[i].scale;
        return Vec3{std::abs(size.x), std::abs(size.y), std::abs(size.z)};
    };
    const auto longest = [&](size_t i) {
        const Vec3 size = sizeOf(i);
        return std::max({size.x, size.y, size.z});
    };
    const auto ownerOf = [&](size_t i) { // de quem ele depende, com caixa
        int at = rig.nodes[i].parent;
        while (at >= 0 && !boxes[static_cast<size_t>(at)]) at = rig.nodes[static_cast<size_t>(at)].parent;
        return at;
    };
    const auto merge = [&](size_t i) {
        const int owner = ownerOf(i);
        if (owner < 0) return;
        const NodePose& to = places[static_cast<size_t>(owner)];
        eachCorner(*boxes[i], [&](Vec3 p) {
            const Vec3 local = rotate(inverse(to.rotation), transformPoint(rest[i], p) - to.position);
            include(boxes[static_cast<size_t>(owner)], {local.x / to.scale.x, local.y / to.scale.y, local.z / to.scale.z});
        });
        boxes[i].reset();
    };
    for (size_t i = count; i-- > 0;) // dos filhos para os pais
        if (boxes[i] && longest(i) < height * kSmallest) merge(i);
    for (;;) {
        size_t total = 0, least = count;
        for (size_t i = 0; i < count; ++i) {
            if (!boxes[i]) continue;
            ++total;
            if (ownerOf(i) >= 0 && (least == count || longest(i) < longest(least))) least = i;
        }
        if (total <= kMostParts || least == count) break;
        merge(least);
    }

    RagdollPlan plan;
    std::vector<int> partOf(count, -1);
    float volume = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!boxes[i] || plan.parts.size() == kMostParts) continue;
        const int owner = ownerOf(i);
        RagdollPart part{.node = static_cast<uint32_t>(i)};
        if (!plan.parts.empty()) part.parent = owner >= 0 ? partOf[static_cast<size_t>(owner)] : 0;
        part.center = (boxes[i]->min + boxes[i]->max) * (0.5f) * places[i].scale;
        const float thinnest = height * 0.03f;
        const Vec3 size = sizeOf(i) * 0.92f; // folga entre uma parte e outra
        part.size = {std::max(size.x, thinnest), std::max(size.y, thinnest), std::max(size.z, thinnest)};
        if (length(part.center) > height * 0.01f) part.axis = normalize(part.center);
        part.share = part.size.x * part.size.y * part.size.z;
        volume += part.share;
        partOf[i] = static_cast<int>(plan.parts.size());
        plan.parts.push_back(part);
    }
    if (plan.parts.size() < 2) return {}; // sem juntas, não há o que amolecer
    for (RagdollPart& part : plan.parts) part.share = 0.4f * part.share / volume + 0.6f / static_cast<float>(plan.parts.size()); // muito desiguais tremem

    // Como cada parte gira em relação à anterior, em todas as animações.
    std::vector<std::vector<Quat>> seen(plan.parts.size());
    std::vector<Mat3x4> nodes(count);
    const auto observe = [&] {
        placeNodes(rig, pose, nodes);
        for (size_t i = 0; i < plan.parts.size(); ++i) {
            const RagdollPart& part = plan.parts[i];
            if (part.parent < 0) continue;
            const Quat base = split(nodes[plan.parts[static_cast<size_t>(part.parent)].node]).rotation;
            seen[i].push_back(normalize(inverse(base) * split(nodes[part.node]).rotation));
        }
    };
    restPose(rig, pose);
    observe();
    for (const Clip& clip : rig.clips)
        for (int i = 0; i < kSamples; ++i) {
            sampleClip(rig, clip, clip.seconds * static_cast<float>(i) / (kSamples - 1), pose);
            observe();
        }

    std::vector<Quat> middle(plan.parts.size());
    for (size_t i = 0; i < plan.parts.size(); ++i) {
        RagdollPart& part = plan.parts[i];
        if (seen[i].empty()) continue;
        // O meio da menor esfera que contém todas: anda até a mais distante, cada vez menos.
        middle[i] = seen[i].front();
        for (int step = 1; step <= 40; ++step) {
            const Quat* farthest = nullptr;
            float most = 0;
            for (const Quat& turn : seen[i])
                if (const float angle = angleOf(inverse(middle[i]) * turn); angle > most) most = angle, farthest = &turn;
            if (!farthest) break;
            middle[i] = blend(middle[i], *farthest, 1.0f / static_cast<float>(step + 1));
        }
        float cone = 0, twist = 0;
        for (const Quat& turn : seen[i]) {
            const Quat from = normalize(inverse(middle[i]) * turn);
            cone = std::max(cone, std::acos(std::clamp(dot(rotate(from, part.axis), part.axis), -1.0f, 1.0f)));
            twist = std::max(twist, twistOf(from, part.axis));
        }
        const bool moves = !rig.clips.empty();
        constexpr float kDegrees = 1 / radians(1);
        part.cone = moves ? std::clamp(cone * kDegrees + 8, 15.0f, 85.0f) : 40;
        part.twist = moves ? std::clamp(twist * kDegrees + 5, 8.0f, 60.0f) : 20;
    }

    // A pose neutra: cada nó como em repouso em relação ao pai, e as partes no meio do que alcançam.
    plan.neutral = rest;
    std::vector<NodePose> placed = places;
    for (size_t i = 0; i < count; ++i) {
        const int parent = rig.nodes[i].parent;
        if (parent < 0) continue;
        const auto above = static_cast<size_t>(parent);
        const Quat turned = normalize(placed[above].rotation * inverse(places[above].rotation));
        placed[i].position = placed[above].position + rotate(turned, places[i].position - places[above].position);
        placed[i].rotation = normalize(turned * places[i].rotation);
        const int part = partOf[i];
        if (part > 0) {
            const RagdollPart& own = plan.parts[static_cast<size_t>(part)];
            placed[i].rotation = normalize(placed[plan.parts[static_cast<size_t>(own.parent)].node].rotation * middle[static_cast<size_t>(part)]);
        }
        plan.neutral[i] = composeAffine(placed[i].position, placed[i].rotation, placed[i].scale);
    }
    return plan;
}

} // namespace eng
