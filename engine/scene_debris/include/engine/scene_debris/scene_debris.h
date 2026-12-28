#pragma once
#include <engine/fracture/shatter.h>
#include <engine/physics/physics_world.h>
#include <engine/ragdoll/ragdoll_plan.h>
#include <engine/scene/components.h>
#include <engine/scene_animation/scene_animation.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// Mostra o tombo de quem tem Ragdoll e os pedaços do que tem Broken. Tem uma física à parte, com cópias do que está em
// volta: nada aqui volta para a partida nem passa pela rede.
class SceneDebris {
public:
    struct Sources {
        std::function<const RagdollPlan*(StringId model)> plan; // nullptr = sem esqueleto que sirva
        // Os pedaços de um modelo neste tamanho; o endereço vale enquanto este objeto existir.
        std::function<const std::vector<Shard>*(StringId model, Vec3 scale, uint32_t pieces)> shards;
        PhysicsWorld::MeshSource meshes; // da colisão
        TerrainSource terrains;
        TilesSource tiles;
    };
    struct Chunk { // um pedaço a desenhar
        const std::vector<Shard>* set = nullptr;
        size_t index = 0;
        Transform place;
        const Model* model = nullptr;       // do que se quebrou
        const Material* material = nullptr; // nullptr = a do modelo
        Color8 inside;
    };

    explicit SceneDebris(Sources sources);
    ~SceneDebris();
    SceneDebris(const SceneDebris&) = delete;
    SceneDebris& operator=(const SceneDebris&) = delete;

    // Depois de SceneAnimation::update(). Muda a pose de quem caiu. physics: a do cliente, que sabe o que há em volta.
    void update(World& world, const PhysicsWorld& physics, SceneAnimation& animation, float seconds);
    void clear(); // ao trocar de cena
    std::span<const Chunk> chunks() const; // até o próximo update()
    size_t bodyCount() const;   // partes e pedaços
    size_t activeCount() const; // os que se movem

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
