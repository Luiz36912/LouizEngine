#pragma once
#include <engine/assets/mesh.h>
#include <engine/ecs/world.h>
#include <engine/physics/body.h>
#include <engine/physics/character.h>
#include <engine/physics/joint.h>
#include <engine/physics/vehicle.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// O passageiro acompanha a plataforma que foi de from para to, sempre em pé.
Transform carried(const Transform& rider, const Transform& from, const Transform& to);

struct RayHit {
    Entity entity;
    Vec3 position;
    Vec3 normal;
    float distance = 0;
};

// Dois corpos começaram a se tocar.
struct Contact {
    Entity a;
    Entity b;
    Vec3 position;
    float speed = 0; // de aproximação, em unidades por segundo
    bool trigger = false;
};

// Personagem: cápsula em pé que anda, sobe degraus e escorrega em rampas íngremes.
struct CharacterShape {
    float radius = 0.5f;
    float height = 2;
};
struct CharacterState {
    Vec3 position; // centro da cápsula
    Vec3 velocity;
    bool grounded = false;
    Ride ride;
};
struct CharacterMove {
    Vec3 walk;           // velocidade desejada no chão; y é ignorado
    float jumpSpeed = 0; // 0 = não pula; só vale com os pés no chão
    bool ghost = false;  // atravessa outros personagens
};

// Colisão e movimento das entidades com Transform e Body. Acompanha sozinho o que
// for criado, alterado ou destruído no mundo.
class PhysicsWorld {
public:
    enum class Mode {
        Simulate, // servidor: move os corpos e escreve em Transform
        Follow,   // cliente: os corpos só acompanham Transform, para consultas e previsão
        Extra,    // cliente: como Simulate, mas menor e sem avisar contatos, para o que é só aparência
    };
    // Malha de um Model, para a forma "model". Pode lançar std::runtime_error.
    using MeshSource = std::function<MeshData(StringId asset)>;

    // world deve viver mais que este objeto.
    PhysicsWorld(World& world, Mode mode, MeshSource meshes = {}, TerrainSource terrains = {}, TilesSource tiles = {});
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void setGravity(Vec3 gravity);

    // Pessoas diferentes podem não ter as mesmas coisas em volta: o que uma não tem não a barra, nem aos raios em que ela é a entidade
    // ignorada. Sem isto, tudo barra a todos.
    using Sight = std::function<bool(Entity person, Entity body)>;
    void setSight(Sight sight);

    // Avança um passo de duração fixa. Em Follow, só atualiza as posições.
    void step(float seconds);
    // Deixa prontas as formas demoradas do que logo vai entrar no mundo. Pode ser chamada de outra linha de execução,
    // junto com tudo o mais.
    void prepare(World& part) const;
    void refresh(); // iguala os corpos ao mundo já, sem avançar o tempo: depois de trocar de cena

    // Contatos iniciados desde a última chamada.
    std::vector<Contact> takeContacts();

    // Primeiro obstáculo entre from e from + path. Ignora triggers e a entidade dada.
    std::optional<RayHit> raycast(Vec3 from, Vec3 path, Entity ignore = {}) const;

    std::vector<Entity> bodiesIn(const Box& area) const; // que barram e ao menos encostam nela, em ordem de índice

    // Calcula um passo de um personagem, sem guardar nada: o mesmo estado e o mesmo
    // cenário dão sempre o mesmo resultado. self é ignorada na colisão.
    CharacterState moveCharacter(Entity self, const CharacterShape& shape, const CharacterState& from,
                                 const CharacterMove& move, float seconds);

    // Quem está sobre uma plataforma vai para onde ela foi desde ride.place, que passa a ser o lugar atual.
    // Chame depois de cada step(), antes de mover o personagem.
    Transform carried(const Transform& rider, Ride& ride) const;
    std::optional<Transform> platformPlace(Entity entity) const; // lugar dela no último passo; vazio se não leva ninguém

    // Só para corpos dinâmicos; nos demais não têm efeito. Valem também para entidades
    // criadas desde o último passo.
    void addImpulse(Entity entity, Vec3 impulse); // kg * unidades / s
    void setVelocity(Entity entity, Vec3 velocity);
    Vec3 velocity(Entity entity) const;

    // O que está parado e barra, para calcular por onde dá para andar: corpos "static", os "dynamic" em repouso
    // e os "kinematic" que não se mexem há meio segundo. Cada chamada de use traz um corpo: seus triângulos, três
    // pontos para cada, e se ele é maciço (senão, é uma malha aberta).
    void still(const Box& area, const std::function<void(std::span<const Vec3> points, bool solid)>& use) const;
    // Onde algo assim surgiu ou sumiu desde a última chamada. Antes da primeira, nada é anotado.
    std::vector<Box> takeStillChanges();

    // Cabe em position um personagem em pé, sem encostar em nada?
    bool fits(const CharacterShape& shape, Vec3 position, Entity ignore = {}) const;

    // Juntas que se romperam desde a última chamada: quem tinha o Joint, que já saiu dela.
    std::vector<Entity> takeBroken();
    // Quanto a junta de holder já andou: graus em "hinge", unidades em "slider", distância em "rope".
    std::optional<float> jointPosition(Entity holder) const;

    // Veículos. O pedido vale até o próximo; sem nenhum, o veículo fica freado.
    void drive(Entity vehicle, const Pedals& pedals);
    const Pedals* pedals(Entity vehicle) const;
    Driving driving(Entity vehicle) const; // no último passo
    std::optional<VehicleState> vehicleState(Entity vehicle) const; // vazio se ainda não tem corpo
    void setVehicleState(Entity vehicle, const VehicleState& state);

    // Só em Follow: este veículo passa a ser simulado aqui, para responder antes de o servidor confirmar. Os outros
    // corpos ficam parados onde estão, e os "dynamic" mais leves não o seguram. Inválida = nenhum.
    void predict(Entity vehicle);
    Entity predicted() const;
    void advance(float seconds); // um passo dele; step() continua a acompanhar os demais

    size_t bodyCount() const;
    size_t activeCount() const; // corpos em movimento; os parados não custam nada

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
