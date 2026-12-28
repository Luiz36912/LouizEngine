#include <engine/script/scripts.h>

#include "api.h"
#include "values.h"
#include "vm.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eng {

using script::Environment;

struct Scripts::Impl {
    script::Context context;
    script::Vm vm;
    StringId gameScript;
    std::unique_ptr<Environment> game;
    std::map<uint32_t, std::unique_ptr<Environment>> environments; // por Entity::index
    uint32_t stamp = 0;
    bool sceneStarted = false; // falta avisar os scripts
    std::vector<Entity> partsLoaded; // idem

    Impl(World& world, const Registry& registry, PhysicsWorld& physics, ScriptConfig config)
        : context{.world = world,
                  .registry = registry,
                  .physics = physics,
                  .gui = config.gui,
                  .saves = config.saves,
                  .walkers = config.walkers,
                  .seats = config.seats,
                  .names = script::Names(registry),
                  .objects = config.objects,
                  .scenes = std::move(config.scenes),
                  .terrains = std::move(config.terrains),
                  .tiles = std::move(config.tiles),
                  .rigs = std::move(config.rigs),
                  .online = config.online,
                  .assets = std::move(config.assets),
                  .actions = std::move(config.actions),
                  .scene = {},
                  .sceneRequest = {},
                  .sounds = {},
                  .replaced = {},
                  .send = {}},
          vm(std::move(config.folder), &context), gameScript(config.game) {
        context.send = [this](Entity target, const char* handler, lua_State* from, int first) {
            send(target, handler, from, first);
        };
        script::registerApi(vm);
        vm.seal();
    }

    // Só aqui scripts são encerrados: nenhum deles está executando neste momento.
    void synchronize() {
        World& world = context.world;
        ++stamp;
        std::vector<Entity> fresh;
        world.each<const Script>([&](Entity entity, const Script& component) {
            const auto found = environments.find(entity.index);
            if (found != environments.end() && found->second->entity == entity &&
                found->second->asset == component.asset && std::ranges::find(context.replaced, entity) == context.replaced.end())
                found->second->seen = stamp;
            else fresh.push_back(entity);
        });
        context.replaced.clear();
        std::erase_if(environments, [&](const auto& entry) {
            if (entry.second->seen == stamp) return false;
            vm.close(*entry.second);
            return true;
        });
        if (!game && !gameScript.empty()) {
            game = vm.open({}, gameScript);
            vm.load(*game);
        }
        for (const Entity entity : fresh) ensure(entity);
    }

    // O script da entidade, começando-o se for novo. nullptr se não houver.
    Environment* ensure(Entity entity) {
        const Script* component = context.world.find<Script>(entity);
        if (!component || component->asset.empty()) return nullptr;
        if (const auto found = environments.find(entity.index); found != environments.end())
            return found->second->entity == entity ? found->second.get() : nullptr; // o antigo ainda será encerrado
        auto& environment = environments[entity.index] = vm.open(entity, component->asset);
        environment->seen = stamp;
        script::pushEntity(environment->state, entity);
        lua_setglobal(environment->state, "entity");
        script::pushJson(environment->state,
                         component->values.isObject() ? component->values : Json::object());
        lua_setglobal(environment->state, "values");
        Environment* result = environment.get();
        vm.load(*result);
        return result;
    }

    void send(Entity target, const char* handler, lua_State* from, int first) {
        vm.checkNesting(from);
        const script::Vm::Unlimited unlimited(vm);
        Environment* environment = ensure(target);
        if (!environment || !script::Vm::handles(*environment, handler)) return;
        const int last = lua_gettop(from);
        const int count = std::max(last - first + 1, 0);
        if (!lua_checkstack(environment->state, 1)) luaL_error(from, "chamadas demais");
        lua_State* thread = vm.begin(*environment, handler);
        lua_rawcheckstack(thread, count);
        for (int i = first; i <= last; ++i) lua_xpush(from, thread, i);
        vm.finish(*environment, thread, count);
    }

    // Chama o tratador se o script o tiver. push empilha os argumentos e devolve quantos.
    template <class F>
    void call(Environment& environment, const char* handler, F&& push) {
        if (!script::Vm::handles(environment, handler)) return;
        lua_State* thread = vm.begin(environment, handler);
        vm.finish(environment, thread, push(thread));
    }

    template <class F>
    void broadcast(const char* handler, F&& push) {
        if (game) call(*game, handler, push);
        for (auto& [index, environment] : environments)
            if (context.world.alive(environment->entity)) call(*environment, handler, push);
    }

    void tell(Entity self, const char* handler) { // sem argumentos
        const auto found = environments.find(self.index);
        if (found == environments.end() || found->second->entity != self || !context.world.alive(self)) return;
        call(*found->second, handler, [](lua_State*) { return 0; });
    }

    void touch(Entity self, Entity other, const Contact& contact) {
        const auto found = environments.find(self.index);
        if (found == environments.end() || found->second->entity != self) return;
        if (!context.world.alive(self) || !context.world.alive(other)) return; // outro script pode ter destruído
        call(*found->second, "onTouch", [&](lua_State* L) {
            script::pushEntity(L, other);
            script::pushVector(L, contact.position);
            lua_pushnumber(L, contact.speed);
            return 3;
        });
    }
};

std::string scriptError(const std::string& name, std::string_view source) {
    try {
        script::compile(name, source);
        return {};
    } catch (const std::runtime_error& error) {
        return error.what();
    }
}

Scripts::Scripts(World& world, const Registry& registry, PhysicsWorld& physics, ScriptConfig config)
    : impl_(std::make_unique<Impl>(world, registry, physics, std::move(config))) {}

Scripts::~Scripts() = default;

void Scripts::step(float seconds) {
    impl_->synchronize();
    if (std::exchange(impl_->sceneStarted, false))
        impl_->broadcast("onSceneStart", [&](lua_State* L) {
            const std::string& name = impl_->context.scene;
            return lua_pushlstring(L, name.data(), name.size()), 1;
        });
    for (const Entity part : std::exchange(impl_->partsLoaded, {}))
        if (impl_->context.world.alive(part)) impl_->broadcast("onPartLoad", [&](lua_State* L) { return script::pushEntity(L, part), 1; });
    if (Walkers* walkers = impl_->context.walkers)
        for (const Walkers::Arrival& arrival : walkers->takeArrivals()) {
            const auto found = impl_->environments.find(arrival.entity.index);
            if (found == impl_->environments.end() || found->second->entity != arrival.entity) continue;
            if (!impl_->context.world.alive(arrival.entity) || walkers->walking(arrival.entity)) continue; // já tem outra ordem
            impl_->call(*found->second, "onArrive", [&](lua_State* L) { return lua_pushboolean(L, arrival.reached), 1; });
        }
    impl_->vm.advance(seconds);
    if (impl_->game) impl_->vm.callStep(*impl_->game, seconds);
    for (auto& [index, environment] : impl_->environments)
        if (impl_->context.world.alive(environment->entity)) impl_->vm.callStep(*environment, seconds);
}

void Scripts::playerJoined(Entity player) {
    impl_->broadcast("onPlayerJoin", [&](lua_State* L) { return script::pushEntity(L, player), 1; });
}
void Scripts::playerLeft(Entity player) {
    impl_->broadcast("onPlayerLeave", [&](lua_State* L) { return script::pushEntity(L, player), 1; });
}

void Scripts::clicked(Entity player, const std::string& action, const Json& fields) {
    impl_->broadcast("onClick", [&](lua_State* L) {
        script::pushEntity(L, player);
        lua_pushlstring(L, action.data(), action.size());
        script::pushJson(L, fields);
        return 3;
    });
}

// Avisa o script do assento e o do veículo em que ele está.
void Scripts::seated(const Seats::Change& change) {
    for (const Entity self : {change.seat, change.carrier}) {
        const auto found = impl_->environments.find(self.index);
        if (found == impl_->environments.end() || found->second->entity != self) continue;
        if (!impl_->context.world.alive(self) || !impl_->context.world.alive(change.person)) continue;
        impl_->call(*found->second, change.sat ? "onSit" : "onStandUp", [&](lua_State* L) {
            script::pushEntity(L, change.person);
            script::pushEntity(L, change.seat);
            return 2;
        });
        if (change.seat == change.carrier) break;
    }
}

void Scripts::jointBroken(Entity entity) { impl_->tell(entity, "onJointBreak"); }
void Scripts::shattered(Entity entity) { impl_->tell(entity, "onShatter"); }

void Scripts::touched(const Contact& contact) {
    impl_->touch(contact.a, contact.b, contact);
    impl_->touch(contact.b, contact.a, contact);
}

void Scripts::partLoaded(Entity part) { impl_->partsLoaded.push_back(part); }

void Scripts::partUnloading(Entity part) {
    if (std::erase(impl_->partsLoaded, part) > 0) return; // entrou e saiu sem ninguém notar
    impl_->broadcast("onPartUnload", [&](lua_State* L) { return script::pushEntity(L, part), 1; });
}

void Scripts::sceneStarted(const std::string& name) {
    impl_->partsLoaded.clear();
    impl_->context.scene = name;
    impl_->sceneStarted = true;
}

std::optional<std::string> Scripts::takeSceneRequest() { return std::exchange(impl_->context.sceneRequest, {}); }

std::vector<ScriptBreak> Scripts::takeBreaks() { return std::exchange(impl_->context.breaks, {}); }
std::vector<ScriptSound> Scripts::takeSounds() { return std::exchange(impl_->context.sounds, {}); }

bool Scripts::reloadChanged() {
    if (!impl_->vm.refresh()) return false;
    for (auto& [index, environment] : impl_->environments) impl_->vm.close(*environment);
    impl_->environments.clear();
    if (impl_->game) impl_->vm.close(*impl_->game);
    impl_->game.reset();
    impl_->vm.forgetModules();
    impl_->synchronize();
    return true;
}

} // namespace eng
