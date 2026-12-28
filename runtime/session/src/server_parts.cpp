#include "server_parts.h"

#include <engine/core/log.h>
#include <engine/scene/audience.h>
#include <engine/scene/hierarchy.h>
#include <session/game.h>

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kCheckEvery = kTickRate / 10;
constexpr uint32_t kGuestsEvery = kTickRate / 20; // antes que caiam muito
constexpr uint32_t kLinger = kTickRate * 3; // ninguém mais por perto: espera um pouco antes de tirar
constexpr float kJump = 12;                 // foi levado para outro lugar

// De qual parte a entidade é. Só no servidor.
struct FromPart {
    uint32_t index = 0;
};

// Quem já tem a parte se afasta mais um pouco antes de perdê-la: na divisa, ela não fica indo e vindo.
float reach(const WorldPart& part, bool has) {
    const float distance = std::max(part.distance, 0.0f);
    return has ? distance + std::max(distance * 0.2f, 5.0f) : distance;
}

} // namespace

ServerParts::ServerParts(Scene& scene, const Registry& registry, const std::map<std::string, std::string>& files, const ObjectLibrary& objects,
                         PhysicsWorld& physics, ReplicationServer& replication, Hooks hooks)
    : scene_(scene), registry_(registry), replication_(replication), hooks_(std::move(hooks)), plan_(files, objects),
      builder_(registry, files, objects, {.prepare = [&physics](World& part) { removeSpawns(part); physics.prepare(part); }, .describe = true}) {}

void ServerParts::restart() {
    builder_.forget();
    orders_.clear();
    parts_.clear();
    views_.clear();
    std::vector<ReplicationServer::Range> ranges;
    for (PartPlan& plan : plan_.plan(scene_)) {
        ranges.push_back({plan.firstId, plan.count});
        Part& part = parts_.emplace_back();
        part.plan = std::move(plan);
    }
    replication_.restart(scene_.networkedCount, std::move(ranges));
}

bool ServerParts::update(uint32_t tick, std::span<const Viewer> viewers) {
    if (parts_.empty()) return false;
    for (PartBuilder::Built& built : builder_.take()) {
        const uint32_t index = built.part;
        if (parts_[index].state == Part::State::Building && parts_[index].serial == built.serial) enter(index, std::move(built));
    }

    bool due = tick % kCheckEvery == 0;
    std::vector<bool> arrived(viewers.size()); // entrou na cena ou foi levado: não pode esperar
    for (size_t i = 0; i < viewers.size(); ++i) {
        View& view = views_[viewers[i].peer];
        arrived[i] = view.parts.empty() || length(viewers[i].position - view.position) > kJump;
        view.parts.resize(parts_.size());
        due |= arrived[i];
    }
    bool entered = false;
    for (uint32_t index = 0; due && index < parts_.size(); ++index) {
        Part& part = parts_[index];
        const WorldPart* found = scene_.world.find<WorldPart>(part.plan.holder);
        const WorldPart settings = found ? *found : WorldPart{.mode = StringId("never")};
        const bool always = settings.mode == StringId("always");
        const bool near = settings.mode == StringId("near"), closed = settings.mode == StringId("never");
        const Audience* audience = scene_.world.find<Audience>(part.plan.holder);
        bool needed = always && !audience;
        bool now = false;
        for (size_t i = 0; i < viewers.size(); ++i) {
            View::One& one = views_[viewers[i].peer].parts[index];
            const float distance = distanceTo(part.plan, viewers[i].position);
            const float limit = reach(settings, one.wanted);
            const bool wanted = (!audience || audience->has(viewers[i].person)) &&
                                (always || (near && (distance <= limit || strayNear(part, index, viewers[i].position, limit))));
            const bool urgent = wanted && (arrived[i] || distance <= 0);
            needed |= wanted;
            now |= urgent && part.state != Part::State::In;
            if (wanted == one.wanted) continue;
            one = {.wanted = wanted, .ready = false, .tick = tick};
            if (!wanted) replication_.hide(viewers[i].peer, index);
            orders_.push_back({viewers[i].peer, index, tick, wanted, urgent});
        }
        if (needed) part.neededAt = tick;
        if (now) {
            buildNow(index);
            entered = true;
        } else if (needed && part.state == Part::State::Out) {
            part.state = Part::State::Building;
            part.serial = ++serial_;
            builder_.request({index, part.serial, part.plan});
        } else if (!needed && part.state == Part::State::In && (closed || tick - part.neededAt >= kLinger)) { // fechada pelo jogo, sai logo: outra pode ocupar o lugar dela
            leave(part, index);
        }
    }
    if (due)
        for (const Viewer& viewer : viewers) views_[viewer.peer].position = viewer.position;
    for (auto& [peer, view] : views_) // só quando os dois lados a têm
        for (uint32_t index = 0; index < view.parts.size(); ++index)
            if (view.parts[index].ready && parts_[index].state == Part::State::In) replication_.show(peer, index);
    if (tick % kGuestsEvery == 0) keepGuests();
    return entered;
}

bool ServerParts::loading(uint32_t peer) const {
    const auto view = views_.find(peer);
    return view != views_.end() && std::ranges::any_of(view->second.parts, [](const View::One& one) { return one.wanted && !one.ready; });
}

bool ServerParts::hides(Entity entity, Entity person) const {
    const FromPart* from = scene_.world.find<FromPart>(entity);
    const Audience* audience = from ? scene_.world.find<Audience>(parts_[from->index].plan.holder) : nullptr;
    return audience && !audience->has(person);
}

void ServerParts::ready(uint32_t peer, uint32_t part, uint32_t tick) {
    const auto view = views_.find(peer);
    if (view == views_.end() || part >= view->second.parts.size()) return;
    View::One& one = view->second.parts[part];
    if (one.wanted && one.tick == tick) one.ready = true; // senão, já houve outra ordem
}

void ServerParts::buildNow(uint32_t index) {
    Part& part = parts_[index];
    part.state = Part::State::Building;
    part.serial = ++serial_; // o que estiver sendo montado na outra linha não serve mais
    enter(index, builder_.build({index, part.serial, part.plan}));
}

void ServerParts::enter(uint32_t index, PartBuilder::Built built) {
    Part& part = parts_[index];
    if (!built.error.empty()) { // conferido ao abrir a cena: só um componente com valor inválido chega aqui
        log::error("Uma parte do mundo não abriu: {}", built.error);
        built.world = World();
        built.fresh.clear();
    }
    part.state = Part::State::In;
    part.entities = adopt(scene_.world, std::move(built.world));
    part.fresh = std::move(built.fresh);
    for (const Entity entity : part.entities) scene_.world.add<FromPart>(entity, {index});
    replication_.openPart(index, part.entities);
    restore(part);
    if (hooks_.loaded && scene_.world.alive(part.plan.holder)) hooks_.loaded(part.plan.holder);
}

void ServerParts::leave(Part& part, uint32_t index) {
    World& world = scene_.world;
    if (hooks_.unloading && world.alive(part.plan.holder)) hooks_.unloading(part.plan.holder);
    guardGuests([&](Vec3 at) { return distanceTo(part.plan, at) <= 0; }, part);
    const WorldPart* settings = world.find<WorldPart>(part.plan.holder);
    part.saved.clear();
    if (settings && settings->remember) save(part, index);
    std::erase_if(part.entities, [&](Entity entity) { return !world.has<FromPart>(entity); });
    destroyTrees(world, part.entities);
    replication_.closePart(index);
    part.entities.clear();
    part.fresh.clear();
    part.state = Part::State::Out;
}

void ServerParts::save(Part& part, uint32_t index) {
    World& world = scene_.world;
    std::unordered_map<uint32_t, uint32_t> order; // por Entity::index
    for (uint32_t i = 0; i < part.entities.size(); ++i)
        if (world.alive(part.entities[i])) order[part.entities[i].index] = i;
    for (uint32_t i = 0; i < part.entities.size(); ++i) {
        const Entity entity = part.entities[i];
        Saved& saved = part.saved.emplace_back();
        const FromPart* from = world.find<FromPart>(entity);
        saved.gone = !from || from->index != index;
        if (saved.gone) continue;
        if (const Parent* parent = world.find<Parent>(entity))
            if (const auto known = order.find(parent->entity.index); known != order.end()) saved.parent = known->second;
        Json look = saveEntity(registry_, world, entity);
        if (!(look == part.fresh[i])) saved.look = std::move(look);
    }
}

// As entidades estão como no arquivo: deixa-as como ficaram.
void ServerParts::restore(Part& part) {
    World& world = scene_.world;
    if (part.saved.size() == part.entities.size()) {
        std::vector<Entity> gone;
        for (size_t i = 0; i < part.saved.size(); ++i) {
            const Saved& saved = part.saved[i];
            if (saved.gone) gone.push_back(part.entities[i]);
            else setParent(world, part.entities[i], saved.parent ? part.entities[*saved.parent] : Entity{});
        }
        destroyTrees(world, gone);
        for (size_t i = 0; i < part.saved.size(); ++i) {
            const std::optional<Json>& look = part.saved[i].look;
            if (!look || !world.alive(part.entities[i])) continue;
            const Json& components = look->at("components");
            const Json& before = part.fresh[i].at("components");
            for (const ComponentType& type : registry_.types()) {
                const Json* value = components.find(type.name);
                const Json* old = before.find(type.name);
                if (!value && old) type.remove(world, part.entities[i]);
                else if (value && !(old && *old == *value)) type.loadJson(world, part.entities[i], *value);
            }
        }
    }
    for (const Json& guest : std::exchange(part.guests, {})) loadTree(registry_, guest, world);
}

// Algo da parte que se afastou dela, ou que alguém carrega, a mantém no mundo enquanto houver alguém perto.
bool ServerParts::strayNear(const Part& part, uint32_t index, Vec3 point, float distance) {
    if (part.state != Part::State::In) return false;
    World& world = scene_.world;
    for (const Entity entity : part.entities) {
        const FromPart* from = world.find<FromPart>(entity);
        if (!from || from->index != index || !world.has<Networked>(entity)) continue;
        const Parent* parent = world.find<Parent>(entity);
        if (parent && world.has<FromPart>(parent->entity)) continue; // vai com o pai
        const Attachment* attached = world.find<Attachment>(entity);
        const Entity at = attached && world.alive(attached->owner) ? attached->owner : entity;
        if (!world.has<Transform>(at)) continue;
        const Vec3 place = worldTransform(world, at).position;
        if (length(place - point) <= distance && distanceTo(part.plan, place) > 0) return true;
    }
    return false;
}

// Tira do mundo, para voltar junto com a parte, o que cairia no vazio ou andaria nele sem ela.
void ServerParts::guardGuests(const std::function<bool(Vec3)>& take, Part& part) {
    World& world = scene_.world;
    std::vector<Entity> guests;
    const auto consider = [&](Entity entity, const Transform& transform) {
        if (world.has<Controls>(entity) || world.has<Parent>(entity) || world.has<Broken>(entity)) return;
        const FromPart* from = world.find<FromPart>(entity);
        if (from && &parts_[from->index] == &part) return; // é dela
        if (take(transform.position)) guests.push_back(entity);
    };
    world.each<const Character, const Transform>([&](Entity entity, const Character&, const Transform& transform) { consider(entity, transform); });
    world.each<const Body, const Transform>([&](Entity entity, const Body& body, const Transform& transform) {
        if (body.motion == StringId("dynamic") && !world.has<Character>(entity)) consider(entity, transform);
    });
    for (const Entity guest : guests) part.guests.push_back(saveTree(registry_, world, guest));
    destroyTrees(world, guests);
}

void ServerParts::keepGuests() {
    for (Part& part : parts_) {
        if (part.state != Part::State::Out) continue;
        const WorldPart* settings = scene_.world.find<WorldPart>(part.plan.holder);
        if (!settings || settings->mode == StringId("never")) continue;
        guardGuests(
            [&](Vec3 at) {
                return distanceTo(part.plan, at) <= 0 && std::ranges::none_of(parts_, [&](const Part& other) { // onde duas se cruzam
                    return other.state != Part::State::Out && distanceTo(other.plan, at) <= 0;
                });
            },
            part);
    }
}

} // namespace eng
