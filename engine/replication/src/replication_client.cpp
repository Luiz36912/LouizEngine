#include <engine/replication/replication_client.h>

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <iterator>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {
constexpr size_t kMaxSamples = 32;

const Blob& contents(const ScriptPose& pose) { return pose.parts; }
const Blob& contents(const ScriptShapes& shapes) { return shapes.weights; }

template <class T>
T copyOf(const World& world, Entity entity) {
    const T* found = world.find<T>(entity);
    return found ? *found : T{};
}
} // namespace

template <class T>
void ReplicationClient::Track<T>::add(const T& previous, const T& next, double tick, double sendInterval) {
    // O servidor só envia o que muda: se passou um tempo sem novidade, o valor ficou
    // no lugar até pouco antes; senão ele deslizaria durante toda a pausa.
    const double justBefore = tick - sendInterval;
    if (samples.empty() || samples.back().tick < justBefore - 2.0 * sendInterval)
        samples.push_back({justBefore, samples.empty() ? previous : samples.back().value});

    const auto position = std::ranges::upper_bound(samples, tick, {}, &Sample::tick);
    samples.insert(position, {tick, next});
    if (samples.size() > kMaxSamples) samples.pop_front();
}

template <class T>
auto ReplicationClient::Track<T>::at(double tick) -> Between {
    if (samples.empty()) return {};
    while (samples.size() > 1 && samples[1].tick <= tick) samples.pop_front();
    const Sample& from = samples.front();
    if (samples.size() == 1) return from.tick <= tick ? Between{&from.value, &from.value, 1} : Between{};
    const Sample& to = samples[1];
    return {&from.value, &to.value, static_cast<float>(std::clamp((tick - from.tick) / (to.tick - from.tick), 0.0, 1.0))};
}

ReplicationClient::ReplicationClient(World& world, const Registry& registry, uint32_t sendInterval)
    : world_(world), registry_(registry), transformType_(registry.indexOf("Transform")),
      poseType_(registry.indexOf("Pose")), shapesType_(registry.indexOf("Shapes")), sendInterval_(sendInterval) {
    restart();
}

void ReplicationClient::restart(std::vector<Range> parts) {
    predicted_ = {};
    parts_ = std::move(parts);
    open_.assign(parts_.size(), false);
    records_.clear();
    orphans_.clear();
    world_.each<Networked>(
        [&](Entity entity, const Networked& networked) { records_[networked.id].entity = entity; });
}

void ReplicationClient::openPart(size_t part, std::span<const Entity> entities, uint32_t tick) {
    open_[part] = true;
    for (const Entity entity : entities)
        if (const Networked* networked = world_.find<Networked>(entity)) {
            Record& record = records_[networked->id] = {};
            record.entity = entity;
            record.since = tick;
        }
}

void ReplicationClient::closePart(size_t part, uint32_t tick) {
    open_[part] = false;
    const Range range = parts_[part];
    for (uint32_t id = range.first; id < range.first + range.count; ++id) records_.erase(id);
    for (auto& [id, record] : records_) { // o que estava preso a ela volta inteiro, se ela voltar
        if (record.version == 0 || world_.alive(record.entity)) continue;
        record = {};
        record.since = tick;
    }
}

Entity ReplicationClient::find(uint32_t networkId) const {
    const auto found = records_.find(networkId);
    return found != records_.end() && world_.alive(found->second.entity) ? found->second.entity : Entity{};
}

bool ReplicationClient::apply(ByteReader& in, uint32_t tick) {
    while (in.remaining() > 0) {
        const uint32_t id = in.u32();
        const uint32_t version = in.u32();
        const auto state = in.bytes(in.u16());
        if (in.failed()) return false;
        const auto part = std::ranges::upper_bound(parts_, id, {}, &Range::first);
        if (part != parts_.begin()) {
            const Range& range = *std::prev(part);
            if (id < range.first + range.count && !open_[static_cast<size_t>(part - parts_.begin()) - 1]) continue; // atrasado
        }

        Record& record = records_[id];
        if (version <= record.version || tick <= record.since) continue; // repetido ou fora de ordem
        record.version = version;
        if (state.empty()) {
            destroyTree(world_, record.entity);
            record.forgetPast();
            continue;
        }
        const bool created = !world_.alive(record.entity);
        if (created) {
            record.entity = world_.create();
            record.forgetPast();
            world_.add<Networked>(record.entity, {id});
        }
        if (!applyState(id, record, created, state, tick)) return false;
        if (std::exchange(record.moved, false)) orphans_.push_back(id);
    }
    return placeChildren();
}

bool ReplicationClient::placeChildren() {
    bool valid = true;
    std::erase_if(orphans_, [&](uint32_t id) {
        const Record& record = records_[id];
        if (!world_.alive(record.entity)) return true;
        const Entity parent = record.parent ? find(record.parent) : Entity{};
        if (record.parent && !world_.alive(parent)) return false; // vem em outro pacote
        try {
            setParent(world_, record.entity, parent);
        } catch (const std::logic_error&) { // um dentro do outro
            valid = false;
        }
        return true;
    });
    return valid;
}

template <class T>
void ReplicationClient::keep(Track<T>& track, Entity entity, const T& worn, bool present, bool included, uint32_t tick) {
    if (!present) track.samples.clear();
    if (!present || !included) return;
    const T& next = world_.get<T>(entity);
    const uint32_t last = track.samples.empty() ? worn.cut : track.samples.back().value.cut;
    if (contents(worn).empty() || next.cut != last) track.jump(next, tick);
    else track.add(worn, next, tick, sendInterval_);
}

template <class T>
void ReplicationClient::show(Track<T>& track, Entity entity, double tick) {
    const auto [from, to, t] = track.at(tick);
    T* target = from ? world_.find<T>(entity) : nullptr;
    if (!target) return;
    *target = *to; // quem a desenha mistura as duas
    target->before = contents(*from);
    target->mix = t;
}

bool ReplicationClient::applyState(uint32_t id, Record& record, bool created, std::span<const std::byte> state,
                                   uint32_t tick) {
    const Transform* current = world_.find<Transform>(record.entity);
    const bool smooth = !created && current;
    const Transform shown = current ? *current : Transform{};
    const auto leaps = [&] {
        const Leap* leap = world_.find<Leap>(record.entity);
        return leap ? leap->count : 0;
    };
    const uint32_t before = leaps();
    const ScriptPose pose = copyOf<ScriptPose>(world_, record.entity);
    const ScriptShapes shapes = copyOf<ScriptShapes>(world_, record.entity);

    ByteReader in(state);
    const auto mask = [&] { // 48 bits
        const uint32_t low = in.u32();
        return uint64_t{in.u16()} << 32 | low;
    };
    const uint64_t present = mask();
    const uint64_t included = mask(); // os demais presentes não mudaram
    const auto& types = registry_.types();
    for (size_t i = 0; i < types.size(); ++i) {
        if (included >> i & 1) types[i].loadBytes(world_, record.entity, in);
        else if (!(present >> i & 1)) types[i].remove(world_, record.entity);
    }
    if (included >> types.size() & 1) {
        record.parent = in.u32();
        record.moved = true;
    }
    if (in.failed()) return false;
    const auto bit = [](uint64_t bits, size_t type) { return (bits >> type & 1) != 0; };
    keep(record.poses, record.entity, pose, bit(present, poseType_), bit(included, poseType_), tick);
    keep(record.shapes, record.entity, shapes, bit(present, shapesType_), bit(included, shapesType_), tick);
    if (!(included >> transformType_ & 1)) return true;

    Transform& target = world_.get<Transform>(record.entity);
    if (leaps() != before && id != predicted_[0] && id != predicted_[1]) { // já aparece lá, junto com o resto do que mudou
        record.places.jump(target, tick);
        return true;
    }
    record.places.add(smooth ? shown : target, target, tick, sendInterval_);
    if (smooth) target = shown; // interpolate() chega lá aos poucos
    return true;
}

void ReplicationClient::interpolate(double tick) {
    for (auto& [id, record] : records_) {
        if (id != predicted_[0] && id != predicted_[1])
            if (const auto [from, to, t] = record.places.at(tick); from)
                if (Transform* target = world_.find<Transform>(record.entity)) {
                    target->position = blend(from->position, to->position, t);
                    target->rotation = blend(from->rotation, to->rotation, t);
                    target->scale = blend(from->scale, to->scale, t);
                }
        show(record.poses, record.entity, tick);
        show(record.shapes, record.entity, tick);
    }
}

} // namespace eng
