#include "limp_bodies.h"

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace eng {
namespace {

constexpr float kMass = 70;      // kg, de um boneco de altura 2
constexpr float kShared = 0.35f; // do empurrão que as outras partes recebem
constexpr float kReturn = 0.35f; // segundos até a animação voltar
constexpr float kReach = 1.5f;   // de cenário em volta de cada boneco

Mat3x4 rigid(const Transform& t) { return composeAffine(t.position, t.rotation, {1, 1, 1}); }

Mat3x4 inverseOf(const Mat3x4& m) { // com escala, sem inclinação
    Vec3 position, scale;
    Quat rotation;
    decompose(m, position, rotation, scale);
    const Vec3 x = rotate(rotation, {1, 0, 0}), y = rotate(rotation, {0, 1, 0}), z = rotate(rotation, {0, 0, 1});
    const auto row = [&](Vec3 axis, float s) {
        const float k = s != 0 ? 1 / s : 0;
        return toVec4(axis * k, -dot(axis, position) * k);
    };
    return {{row(x, scale.x), row(y, scale.y), row(z, scale.z)}};
}

Mat3x4 blended(const Mat3x4& a, const Mat3x4& b, float t) {
    NodePose from, to;
    decompose(a, from.position, from.rotation, from.scale);
    decompose(b, to.position, to.rotation, to.scale);
    return composeAffine(blend(from.position, to.position, t), blend(from.rotation, to.rotation, t), blend(from.scale, to.scale, t));
}

} // namespace

void LimpBodies::start(World& world, SceneAnimation& animation) {
    std::vector<std::pair<Entity, Ragdoll>> fresh;
    world.each<const Ragdoll, const Model>([&](Entity entity, const Ragdoll& ragdoll, const Model& model) {
        const auto found = people_.find(entity.index);
        if (found != people_.end() && found->second.source == entity && found->second.model == model.asset && found->second.leaving < 0) return;
        if (!animation.nodes(entity).empty()) fresh.emplace_back(entity, ragdoll);
    });
    for (const auto& [entity, ragdoll] : fresh) {
        const RagdollPlan* plan = plans_(world.get<Model>(entity).asset);
        if (plan && !plan->parts.empty()) begin(world, animation, entity, ragdoll, *plan);
    }
}

void LimpBodies::begin(World& world, SceneAnimation& animation, Entity entity, const Ragdoll& ragdoll, const RagdollPlan& plan) {
    if (const auto old = people_.find(entity.index); old != people_.end()) {
        drop(old->second);
        animation.setShift(old->second.source, {});
        people_.erase(old);
    }
    const Transform place = animation.modelPlace(world, entity);
    const std::span<const Mat3x4> nodes = animation.nodes(entity);
    const Rig& rig = *animation.rig(world.get<Model>(entity).asset);
    Person person{.source = entity, .model = world.get<Model>(entity).asset, .plan = &plan, .size = place.scale.y};
    const float size = person.size;
    const uint32_t family = ++families_;
    person.shown.assign(nodes.begin(), nodes.end());
    for (size_t i = 0; i < nodes.size(); ++i) {
        const int parent = rig.nodes[i].parent;
        person.parents.push_back(parent);
        person.frozen.push_back(parent < 0 ? nodes[i] : inverseOf(nodes[static_cast<size_t>(parent)]) * nodes[i]);
    }

    // Onde cada parte fica quando os nós estão assim.
    const auto placed = [&](const Mat3x4& node, const RagdollPart& part) {
        NodePose pose;
        decompose(node, pose.position, pose.rotation, pose.scale);
        const Transform inModel{pose.position + rotate(pose.rotation, part.center), pose.rotation};
        return Transform{place.position + rotate(place.rotation, inModel.position * size), normalize(place.rotation * inModel.rotation)};
    };
    float height = 0;
    for (const RagdollPart& part : plan.parts) height = std::max(height, std::abs(plan.neutral[part.node].rows[1].w));
    const float mass = kMass * std::clamp(size * size * size, 0.05f, 20.0f);
    // O zero das juntas é a posição em que elas surgem: nascem na pose neutra e só depois vão para a de agora.
    for (const RagdollPart& part : plan.parts) {
        const Entity body = bodies_.create();
        bodies_.add<Transform>(body, placed(plan.neutral[part.node], part));
        bodies_.add<Body>(body, {.motion = StringId("dynamic"), .shape = StringId("box"), .size = part.size * size, .offset = {},
                                 .mass = mass * part.share, .friction = 0.8f, .bounce = 0, .trigger = false, .hitSound = {}, .flat = false,
                                 .mesh = {}, .stops = StringId("all")});
        bodies_.add<Family>(body, {family});
        if (part.parent >= 0) {
            Joint joint;
            joint.type = StringId("ball");
            joint.anchor = part.center * -size;
            joint.axis = part.axis;
            joint.max = part.cone;
            joint.twist = part.twist;
            joint.friction = ragdoll.stiffness * mass * part.share * 9 * size;
            joint.with = person.parts[static_cast<size_t>(part.parent)].entity;
            bodies_.add<Joint>(body, joint);
        }
        person.parts.push_back({body, {}});
    }
    physics_.refresh();
    for (size_t i = 0; i < plan.parts.size(); ++i) {
        Part& part = person.parts[i];
        part.before = placed(nodes[plan.parts[i].node], plan.parts[i]);
        bodies_.get<Transform>(part.entity) = part.before;
    }
    physics_.refresh();
    person.anchor = column(nodes[plan.parts[0].node], 3);

    // A parte atingida é a do nó, ou a de que ele depende.
    int hit = ragdoll.part.empty() ? -1 : rig.findNode(ragdoll.part);
    const auto partOf = [&](int node) { return std::ranges::find(plan.parts, static_cast<uint32_t>(node), &RagdollPart::node); };
    while (hit >= 0 && partOf(hit) == plan.parts.end()) hit = rig.nodes[static_cast<size_t>(hit)].parent;
    const Vec3 moving = animation.velocity(entity);
    for (size_t i = 0; i < plan.parts.size(); ++i) {
        const bool struck = hit < 0 || plan.parts[i].node == static_cast<uint32_t>(hit);
        physics_.setVelocity(person.parts[i].entity, moving + ragdoll.push * (struck ? 1 : kShared));
    }
    people_[entity.index] = std::move(person);
}

void LimpBodies::drop(Person& person) {
    for (const Part& part : person.parts) bodies_.destroy(part.entity);
    person.parts.clear();
}

void LimpBodies::beforeStep() {
    for (auto& [index, person] : people_)
        for (Part& part : person.parts) part.before = bodies_.get<Transform>(part.entity);
}

void LimpBodies::present(const World& world, SceneAnimation& animation, float alpha, float seconds) {
    std::erase_if(people_, [&](auto& entry) {
        Person& person = entry.second;
        const Model* model = world.find<Model>(person.source);
        if (!model || model->asset != person.model) {
            drop(person);
            animation.setShift(person.source, {});
            return true;
        }
        const std::span<Mat3x4> nodes = animation.editNodes(person.source);
        if (nodes.size() != person.shown.size()) return false;

        if (!world.has<Ragdoll>(person.source)) { // volta aos poucos à animação
            drop(person);
            person.leaving = std::max(person.leaving, 0.0f) + seconds;
            const float back = std::min(person.leaving / kReturn, 1.0f);
            animation.setShift(person.source, person.shift * (1 - back));
            if (back >= 1) return true;
            for (size_t i = 0; i < nodes.size(); ++i) nodes[i] = blended(person.shown[i], nodes[i], back * back * (3 - 2 * back));
            return false;
        }

        const auto at = [&](const Part& part) {
            const Transform& now = bodies_.get<Transform>(part.entity);
            return Transform{blend(part.before.position, now.position, alpha), blend(part.before.rotation, now.rotation, alpha)};
        };
        // O modelo acompanha a primeira parte; os nós são em relação a ele.
        animation.setShift(person.source, {});
        Transform place = animation.modelPlace(world, person.source);
        const RagdollPart& root = person.plan->parts[0];
        const Transform first = at(person.parts[0]);
        const Vec3 joint = first.position - rotate(first.rotation, root.center * person.size);
        person.shift = joint - (place.position + rotate(place.rotation, person.anchor * person.size));
        animation.setShift(person.source, person.shift);
        place.position += person.shift;

        const Mat3x4 toModel = inverseOf(composeAffine(place.position, place.rotation, {person.size, person.size, person.size}));
        for (size_t i = 0; i < nodes.size(); ++i) {
            const int parent = person.parents[i];
            nodes[i] = parent < 0 ? person.frozen[i] : nodes[static_cast<size_t>(parent)] * person.frozen[i];
            const auto part = std::ranges::find(person.plan->parts, static_cast<uint32_t>(i), &RagdollPart::node);
            if (part == person.plan->parts.end()) continue;
            Vec3 position, scale; // a escala do nó não muda
            Quat rotation;
            decompose(nodes[i], position, rotation, scale);
            const Mat3x4 moved = toModel * rigid(at(person.parts[static_cast<size_t>(part - person.plan->parts.begin())]));
            decompose(moved, position, rotation, position);
            nodes[i] = composeAffine(column(moved, 3) - rotate(rotation, part->center), rotation, scale);
        }
        person.shown.assign(nodes.begin(), nodes.end());
        return false;
    });
}

void LimpBodies::addAreas(std::vector<Box>& areas) const {
    for (const auto& [index, person] : people_) {
        if (person.parts.empty()) continue;
        Box area;
        bool first = true;
        for (const Part& part : person.parts) {
            const Vec3 p = bodies_.get<Transform>(part.entity).position;
            const Vec3 ahead = p + (p - part.before.position) * 8; // até a próxima busca
            for (const Vec3 q : {p, ahead}) {
                if (std::exchange(first, false)) area = {q, q};
                area.min = {std::min(area.min.x, q.x), std::min(area.min.y, q.y), std::min(area.min.z, q.z)};
                area.max = {std::max(area.max.x, q.x), std::max(area.max.y, q.y), std::max(area.max.z, q.z)};
            }
        }
        const Vec3 margin = Vec3{kReach, kReach, kReach} * std::max(person.size, 0.2f);
        areas.push_back({area.min - margin, area.max + margin});
    }
}

void LimpBodies::wake() {
    for (const auto& [index, person] : people_)
        for (const Part& part : person.parts) physics_.addImpulse(part.entity, {0, -0.01f, 0});
}

void LimpBodies::clear() {
    for (auto& [index, person] : people_) drop(person);
    people_.clear();
}

size_t LimpBodies::partCount() const {
    size_t count = 0;
    for (const auto& [index, person] : people_) count += person.parts.size();
    return count;
}

} // namespace eng
