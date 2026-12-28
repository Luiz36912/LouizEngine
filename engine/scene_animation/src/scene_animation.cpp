#include <engine/scene_animation/scene_animation.h>

#include <engine/animation/pose_data.h>
#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace eng {
namespace {
constexpr int kMaxDepth = 32;         // presos uns aos outros; também corta ciclos
constexpr float kFallSpeed = 3;       // sem Moving, acima disto está no ar

// Os nós de uma lista de nomes separados por vírgulas.
std::vector<size_t> partsOf(const Rig& rig, std::string_view names) {
    std::vector<size_t> found;
    while (!names.empty()) {
        const size_t end = std::min(names.find(','), names.size());
        std::string_view name = names.substr(0, end);
        names.remove_prefix(std::min(end + 1, names.size()));
        while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
        if (const int part = name.empty() ? -1 : rig.findNode(StringId(name)); part >= 0) found.push_back(static_cast<size_t>(part));
    }
    return found;
}

// As partes de uma lista e o que depende delas.
std::vector<bool> branches(const Rig& rig, std::string_view names) {
    std::vector<bool> inside(rig.nodes.size());
    for (const size_t part : partsOf(rig, names)) inside[part] = true;
    for (size_t i = 0; i < inside.size(); ++i) // quem depende de outro vem depois dele
        if (const int parent = rig.nodes[i].parent; parent >= 0 && inside[static_cast<size_t>(parent)]) inside[i] = true;
    return inside;
}

// Encolhe até sumir, no próprio lugar, as partes de without e, se houver only, todas as que não são dela.
void removeParts(const Rig& rig, StringId without, StringId only, std::vector<Mat3x4>& nodes) {
    if (without.empty() && only.empty()) return;
    const std::vector<bool> gone = branches(rig, without.text()), kept = branches(rig, only.text());
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (!gone[i] && (only.empty() || kept[i])) continue;
        const Vec3 at = column(nodes[i], 3);
        nodes[i] = composeAffine(at, {}, {0, 0, 0});
    }
}

// O modelo olha para +Z, com +Y para cima: a direita dele é -X.
void turnPart(const Rig& rig, size_t first, float yaw, float pitch, std::vector<Mat3x4>& nodes) {
    Vec3 pivot, size;
    Quat facing;
    decompose(nodes[first], pivot, facing, size);
    const Mat3x4 turn = composeAffine(Vec3{}, normalize(axisAngle({0, 1, 0}, radians(yaw)) * axisAngle({-1, 0, 0}, radians(pitch))), {1, 1, 1});
    const Mat3x4 whole = composeAffine(pivot, {}, {1, 1, 1}) * turn * composeAffine(pivot * -1.0f, {}, {1, 1, 1});
    std::vector<bool> inside(nodes.size());
    for (size_t i = first; i < nodes.size(); ++i) { // quem depende de outro vem depois dele
        const int parent = rig.nodes[i].parent;
        inside[i] = i == first || (parent >= 0 && inside[static_cast<size_t>(parent)]);
        if (inside[i]) nodes[i] = whole * nodes[i];
    }
}

// Com mais de uma parte na lista, o giro se divide entre elas: um pescoço comprido se curva em vez de quebrar em um ponto só.
void look(const Rig& rig, const Gaze& gaze, std::vector<Mat3x4>& nodes) {
    const std::vector<size_t> parts = partsOf(rig, gaze.part.text());
    const float share = parts.empty() ? 0 : 1 / static_cast<float>(parts.size());
    for (const size_t part : parts) turnPart(rig, part, gaze.yaw * share, gaze.pitch * share, nodes);
}
} // namespace

template <class T>
void SceneAnimation::animateAll(World& world, float seconds) {
    world.each<const T, const Model>([&](Entity entity, const T&, const Model&) {
        if (nodes(entity).empty()) animate(world, entity, seconds); // uma vez só, mesmo com mais de um destes componentes
    });
}

void SceneAnimation::update(World& world, float seconds) {
    for (State& state : states_) state.used = false;
    animateAll<ScriptPose>(world, seconds);
    animateAll<Animation>(world, seconds);
    animateAll<Gait>(world, seconds);
    animateAll<Ragdoll>(world, seconds);
    animateAll<Feet>(world, seconds);
    attachments_ = false;
    world.each<const Attachment>([&](Entity, const Attachment&) { attachments_ = true; });
}

void SceneAnimation::animate(World& world, Entity entity, float seconds) {
    const StringId asset = world.get<Model>(entity).asset;
    const Rig* rig = rigs_(asset);
    if (!rig) return;
    if (entity.index >= states_.size()) states_.resize(entity.index + 1);
    State& state = states_[entity.index];
    if (state.generation != entity.generation || state.asset != asset || state.nodes.empty()) {
        state = {};
        state.generation = entity.generation;
        state.asset = asset;
    }
    state.used = true;

    AnimatorInput input;
    if (const Animation* animation = world.find<Animation>(entity)) {
        input.clip = findClip(*rig, asset, animation->clip);
        input.speed = animation->speed;
        input.loop = animation->loop;
        input.blend = animation->blend;
        input.start = animation->start;
        input.again = animation->again;
        input.times = animation->times;
        if (animation->times > 0) input.action = findClip(*rig, asset, animation->action);
        if (!animation->part.empty()) input.part = rig->findNode(animation->part);
    }
    if (const Gait* gait = world.find<Gait>(entity)) {
        input.walks = true;
        state.grounded = true;
        input.idle = findClip(*rig, asset, gait->idle);
        input.walk = findClip(*rig, asset, gait->walk);
        input.run = findClip(*rig, asset, gait->run);
        input.air = findClip(*rig, asset, gait->air);
        input.walkSpeed = gait->walkSpeed;
        input.runSpeed = gait->runSpeed;
        const Transform* transform = world.find<Transform>(entity);
        if (const Moving* moving = world.find<Moving>(entity)) {
            input.pace = moving->speed;
            input.grounded = moving->grounded;
            state.grounded = moving->grounded && !moving->seated;
            if (moving->seated) input.idle = findClip(*rig, asset, gait->sit);
        } else if (transform && state.moved && seconds > 0) {
            const Vec3 path = (transform->position - state.position) * (1 / seconds);
            input.pace = std::hypot(path.x, path.z);
            input.grounded = std::abs(path.y) < kFallSpeed;
            state.grounded = input.grounded;
        }
        if (transform) state.position = transform->position;
        state.moved = transform != nullptr;
    }
    const Vec3 at = worldTransform(world, entity).position;
    if (seconds > 0) {
        const Vec3 speed = (at - state.seen) * (1 / seconds);
        constexpr float kFastest = 40; // acima disto, foi levada para outro lugar
        state.velocity = !state.placed || length(speed) > kFastest ? Vec3{} : blend(state.velocity, speed, 0.5f);
        state.seen = at;
        state.placed = true;
    }
    state.animator.update(*rig, input, seconds);
    const ScriptPose* worn = world.find<ScriptPose>(entity);
    const bool ready = worn && !worn->parts.empty();
    if (!ready || !placePose(*rig, worn->parts.bytes(), worn->relative, state.nodes, worn->before.bytes(), worn->mix)) {
        if (ready && missing_.emplace(asset.value(), 0).second) log::warn("a pose dada a \"{}\" é de outro modelo", asset.text());
        state.animator.evaluate(*rig, state.nodes);
    }
    if (const Gaze* gaze = world.find<Gaze>(entity); gaze && (gaze->yaw != 0 || gaze->pitch != 0)) look(*rig, *gaze, state.nodes);
    const Model& model = world.get<Model>(entity);
    removeParts(*rig, model.without, model.only, state.nodes);
}

void SceneAnimation::plantFeet(const World& world, float seconds, const GroundProbe& ground,
                               const std::function<float(StringId asset)>& soleOf) {
    const_cast<World&>(world).each<const Feet, const Model>([&](Entity entity, const Feet& feet, const Model& model) {
        const std::span<Mat3x4> pose = editNodes(entity);
        const Rig* rig = pose.empty() ? nullptr : rigs_(model.asset);
        if (!rig) return;
        State& state = states_[entity.index];
        const bool standing = state.grounded && !world.has<Ragdoll>(entity);
        state.feet.update(*rig, feet, modelPlace(world, entity), model.rotation, soleOf(model.asset), standing, seconds,
                          [&](Vec3 from, Vec3 path) { return ground(from, path, entity); }, pose);
    });
}

int SceneAnimation::findClip(const Rig& rig, StringId asset, StringId name) {
    if (name.empty()) return -1;
    const int found = rig.findClip(name);
    if (found >= 0 || !missing_.emplace(asset.value(), name.value()).second) return found;
    std::string names;
    for (const Clip& clip : rig.clips) names += (names.empty() ? "" : ", ") + clip.name.text();
    log::warn("\"{}\" não tem a animação \"{}\"; tem: {}", asset.text(), name.text(), names);
    return found;
}

std::span<const Mat3x4> SceneAnimation::nodes(Entity entity) const {
    if (entity.index >= states_.size()) return {};
    const State& state = states_[entity.index];
    if (!state.used || state.generation != entity.generation) return {};
    return state.nodes;
}

std::span<Mat3x4> SceneAnimation::editNodes(Entity entity) {
    const std::span<const Mat3x4> found = nodes(entity);
    return found.empty() ? std::span<Mat3x4>{} : std::span(states_[entity.index].nodes);
}

Vec3 SceneAnimation::velocity(Entity entity) const { return nodes(entity).empty() ? Vec3{} : states_[entity.index].velocity; }

void SceneAnimation::setShift(Entity entity, Vec3 shift) {
    if (!nodes(entity).empty()) states_[entity.index].shift = shift;
}

Vec3 SceneAnimation::shiftOf(Entity entity) const {
    if (entity.index >= states_.size()) return {};
    const State& state = states_[entity.index];
    return state.used && state.generation == entity.generation ? state.shift : Vec3{};
}

Transform SceneAnimation::place(const World& world, Entity entity) const {
    Transform at = attachments_ ? placeAt(world, entity, 0) : worldTransform(world, entity);
    if (!attachments_) at.position += shiftOf(entity);
    return at;
}

Transform SceneAnimation::modelPlace(const World& world, Entity entity) const {
    const Model* model = world.find<Model>(entity);
    const Transform at = place(world, entity);
    return model ? modelTransform(at, *model) : at;
}

Transform SceneAnimation::placeAt(const World& world, Entity entity, int depth) const {
    const Transform* own = world.find<Transform>(entity);
    const Transform local = own ? *own : Transform{};
    const Vec3 shift = shiftOf(entity);
    if (depth == kMaxDepth) return local;
    const Parent* parent = world.find<Parent>(entity);
    const Attachment* attachment = world.find<Attachment>(entity);
    const Entity holder = attachment && world.alive(attachment->owner) ? attachment->owner : parent ? parent->entity : Entity{};
    if (!world.alive(holder)) return {local.position + shift, local.rotation, local.scale};
    Transform base = placeAt(world, holder, depth + 1);
    if (!attachment) {
        base = combine(base, local);
        base.position += shift;
        return base;
    }
    if (const Model* model = world.find<Model>(holder)) base = modelTransform(base, *model);
    return combine(combine(base, nodePlace(world, holder, attachment->bone)), local);
}

Transform SceneAnimation::nodePlace(const World& world, Entity entity, StringId name) const {
    const Model* model = world.find<Model>(entity);
    const Rig* rig = model && !name.empty() ? rigs_(model->asset) : nullptr;
    const int node = rig ? rig->findNode(name) : -1;
    if (node < 0) return {};
    std::span<const Mat3x4> all = nodes(entity);
    std::vector<Mat3x4> rest;
    if (all.empty()) {
        Pose pose;
        restPose(*rig, pose);
        rest.resize(pose.size());
        placeNodes(*rig, pose, rest);
        all = rest;
    }
    Transform result;
    decompose(all[static_cast<size_t>(node)], result.position, result.rotation, result.scale);
    result.scale = {1, 1, 1}; // alguns programas exportam o esqueleto em centímetros: não encolhe o que ele segura
    return result;
}

} // namespace eng
