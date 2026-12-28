#pragma once
#include <engine/ecs/world.h>
#include <engine/navigation/map.h>
#include <engine/navigation/search.h>
#include <engine/physics/character.h>
#include <engine/physics/physics_world.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace eng {

// O tamanho de um personagem, arredondado para cima: parecidos usam o mesmo mapa.
WalkerSize walkerSize(const Character& character);
// O que barra, segundo a física. physics deve viver mais que o mapa.
WalkMap::Source obstaclesOf(const PhysicsWorld& physics);

// Leva as entidades com Character que ninguém controla até onde for pedido, desviando de paredes e pessoas.
// Só decide a velocidade de cada uma; quem a move é a partida, com as regras dos jogadores.
class Walkers {
public:
    struct Order {
        Vec3 point;
        Entity target;      // se vier, vai até ela, mesmo que se mova
        float speed = 0;    // 0 = Character::speed, que é o máximo
        float distance = 0; // para antes, a esta distância
    };
    struct Step {
        Entity entity;
        Vec3 velocity;
        bool ghost = false; // atravessa os outros, para sair de um aperto
    };
    struct Arrival {
        Entity entity;
        bool reached = false; // senão, desistiu: não há caminho
    };

    // Devem viver mais que este objeto.
    Walkers(World& world, PhysicsWorld& physics) : world_(world), physics_(physics) {}

    void walkTo(Entity entity, const Order& order); // no lugar da ordem anterior
    void stop(Entity entity);
    bool walking(Entity entity) const;

    // Um passo. Devolve quem precisa ser movido, em pé parado ou não.
    std::span<const Step> step(float seconds);
    std::vector<Arrival> takeArrivals() { return std::exchange(arrivals_, {}); }

    // Calcula na hora, o que pode demorar em lugares por onde ninguém passou ainda.
    Path findPath(Vec3 from, Vec3 to, const Character& character);

private:
    struct Walker {
        Entity entity;
        Order order;
        Path path;
        size_t next = 0; // em path.points
        Vec3 planned;    // o destino quando path foi calculado
        bool hasPath = false;
        bool waiting = false; // na fila de cálculo
        float replanIn = 0;
        Vec3 last;      // onde estava no passo anterior
        Vec3 checkedAt; // para perceber que não sai do lugar
        float checkIn = 1;
        int stuck = 0;
        float ghostFor = 0;
        Vec3 velocity; // neste passo e no anterior
        Vec3 before;
    };
    struct Person { // todos os personagens, em ordem de x
        Entity entity;
        Vec3 position;
        Vec3 velocity;
        float radius = 0;
        float height = 0;
        bool walking = false;
    };

    WalkMap& mapFor(const Character& character);
    void updateMaps();
    void prepare();
    void search();
    void think(Walker& walker, float seconds);
    void follow(Walker& walker, const Character& character, Vec3 feet, float left, float seconds);
    Vec3 around(const Walker& walker, const Character& character, Vec3 position, Vec3 wanted, WalkMap& map) const;
    void finish(Walker& walker, bool reached);
    void plan(Walker& walker);

    World& world_;
    PhysicsWorld& physics_;
    std::map<std::pair<int, int>, std::unique_ptr<WalkMap>> maps_; // por raio e altura
    std::map<uint32_t, Walker> walkers_; // por Entity::index; só quem tem uma ordem
    std::deque<uint32_t> queue_;
    PathSearch search_;
    uint32_t searching_ = UINT32_MAX; // de quem é search_
    std::vector<Person> people_;
    std::vector<Entity> fresh_;
    std::vector<Step> steps_;
    std::vector<Arrival> arrivals_;
    uint32_t tick_ = 0;
};

} // namespace eng
