#pragma once
#include <engine/ecs/world.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/components.h>

#include <utility>
#include <vector>

namespace eng {

// Onde fica quem está sentado em algo que está em carrier.
Transform seatedPlace(const Transform& carrier, const Seated& seated, Vec3 scale);

// Quem está em cada assento. Só o servidor decide.
class Seats {
public:
    struct Change {
        Entity person;
        Entity seat;    // pode ter sido destruído
        Entity carrier; // o veículo, ou o que mais o levar; inválida se for só o assento
        bool sat = false; // senão, saiu
    };

    // Devem viver mais que este objeto.
    Seats(World& world, PhysicsWorld& physics) : world_(world), physics_(physics) {}

    // target: um assento, ou algo que os contenha: vai no primeiro livre, de preferência o de quem dirige. Quem já
    // está sentado troca de lugar. Devolve false se não houver assento livre.
    bool sit(Entity person, Entity target);
    // Fica em pé ao lado, onde couber.
    void standUp(Entity person);
    // A ação "use": senta no assento livre mais próximo ao alcance (em um veículo, no de quem dirige, se
    // estiver livre) ou, se já estiver sentado, sai.
    void use(Entity person);
    // Vai deixar de existir ou trocar de cena.
    void forget(Entity person);

    Entity occupant(Entity seat);  // inválida se livre
    Entity driver(Entity vehicle); // idem
    static Entity vehicleOf(const World& world, const Seated& seated) {
        return seated.driver && world.alive(seated.carrier) ? seated.carrier : Entity{};
    }

    // Depois do passo da física: leva cada um com o seu assento.
    void follow();
    std::vector<Change> takeChanges() { return std::exchange(changes_, {}); }

private:
    void leave(Entity person, bool exists);
    Entity carrierOf(Entity seat) const;
    Transform exitPlace(Entity person, const Seated& seated) const;

    World& world_;
    PhysicsWorld& physics_;
    std::vector<Change> changes_;
};

} // namespace eng
