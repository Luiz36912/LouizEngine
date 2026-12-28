#pragma once
#include <engine/core/json.h>
#include <engine/ecs/world.h>
#include <engine/physics/physics_world.h>
#include <engine/replication/replication_server.h>
#include <engine/scene/scene.h>
#include <engine/streaming/builder.h>
#include <engine/streaming/parts.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace eng {

// As partes do mundo no servidor: quais existem agora, quais cada jogador deve ter e como estavam as que saíram.
class ServerParts {
public:
    struct Viewer { // um jogador que já está na cena
        uint32_t peer = 0;
        Entity person;
        Vec3 position;
    };
    struct Order { // para o cliente
        uint32_t peer = 0;
        uint32_t part = 0;
        uint32_t tick = 0; // identifica a ordem; o cliente o devolve quando a parte está pronta
        bool load = false;
        bool now = false; // antes de qualquer outra coisa: a pessoa já está lá
    };
    struct Hooks {
        std::function<void(Entity holder)> loaded;
        std::function<void(Entity holder)> unloading; // antes de ela sair
    };

    // Todos devem viver mais que este objeto. files e objects não mudam.
    ServerParts(Scene& scene, const Registry& registry, const std::map<std::string, std::string>& files, const ObjectLibrary& objects,
                PhysicsWorld& physics, ReplicationServer& replication, Hooks hooks);

    void check(const Scene& scene) { plan_.plan(scene); } // lança std::runtime_error se as partes dela tiverem problema
    void restart(); // a cena é outra e está como no arquivo; faz o mesmo com a replicação
    // Uma vez por passo. Devolve se alguma parte entrou no mundo na hora, em volta de alguém.
    bool update(uint32_t tick, std::span<const Viewer> viewers);
    std::vector<Order> takeOrders() { return std::exchange(orders_, {}); }
    void ready(uint32_t peer, uint32_t part, uint32_t tick); // o cliente cumpriu a ordem
    void removePeer(uint32_t peer) { views_.erase(peer); }
    bool loading(uint32_t peer) const; // ainda não cumpriu todas
    // A entidade é de uma parte que esta pessoa não tem, porque um script escolheu quem a tem (Audience).
    bool hides(Entity entity, Entity person) const;

private:
    struct Saved { // como uma entidade ficou
        bool gone = false;
        std::optional<Json> look; // vazio = como no arquivo
        std::optional<uint32_t> parent; // na ordem do arquivo
    };
    struct Part {
        PartPlan plan;
        enum class State { Out, Building, In } state = State::Out;
        uint32_t serial = 0; // do último pedido
        uint32_t neededAt = 0;
        std::vector<Entity> entities; // na ordem do arquivo
        std::vector<Json> fresh;
        std::vector<Saved> saved; // vazia = nada a lembrar
        std::vector<Json> guests; // o que não era dela e estava lá quando ela saiu
    };
    struct View { // o que um jogador tem
        struct One {
            bool wanted = false;
            bool ready = false;
            uint32_t tick = 0;
        };
        std::vector<One> parts;
        Vec3 position; // na última conta
    };

    void enter(uint32_t index, PartBuilder::Built built);
    void leave(Part& part, uint32_t index);
    void restore(Part& part);
    void save(Part& part, uint32_t index);
    void buildNow(uint32_t index);
    bool strayNear(const Part& part, uint32_t index, Vec3 point, float distance);
    void guardGuests(const std::function<bool(Vec3)>& take, Part& part);
    void keepGuests();

    Scene& scene_;
    const Registry& registry_;
    ReplicationServer& replication_;
    Hooks hooks_;
    PartFiles plan_;
    std::vector<Part> parts_;
    std::map<uint32_t, View> views_; // por jogador
    std::vector<Order> orders_;
    uint32_t serial_ = 0;
    PartBuilder builder_; // por último: a outra linha usa os demais
};

} // namespace eng
