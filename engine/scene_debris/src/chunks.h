#pragma once
#include <engine/scene_debris/scene_debris.h>

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace eng {

// Os pedaços do que se quebrou.
class Chunks {
public:
    using ShardSource = std::function<const std::vector<Shard>*(StringId model, Vec3 scale, uint32_t pieces)>;
    // Malha de um pedaço, para a colisão: Body "model" com este nome no lugar do arquivo.
    static bool isShard(StringId asset);
    MeshData shardMesh(StringId asset) const;

    Chunks(World& bodies, PhysicsWorld& physics, ShardSource shards) : bodies_(bodies), physics_(physics), shards_(std::move(shards)) {}

    void prepare(World& world); // calcula os pedaços do que pode quebrar, para não atrasar a imagem na hora
    void start(World& world);   // o que acabou de se quebrar
    void beforeStep();
    void present(float alpha, float seconds);
    void addAreas(std::vector<Box>& areas) const;
    void wake();
    void clear();
    bool empty() const { return broken_.empty(); }
    size_t pieceCount() const;
    std::span<const SceneDebris::Chunk> shown() const { return shown_; }

private:
    struct Piece {
        Entity entity;
        size_t index = 0;
        Transform before;
    };
    struct Thing {
        Entity source;
        Model model;
        std::optional<Material> material;
        Color8 inside;
        const std::vector<Shard>* set = nullptr;
        std::vector<Piece> pieces;
        float left = 0; // segundos
    };
    void drop(const Thing& thing);

    World& bodies_;
    PhysicsWorld& physics_;
    ShardSource shards_;
    std::deque<Thing> broken_; // os mais antigos antes; endereços estáveis para shown_
    std::vector<std::pair<const std::vector<Shard>*, size_t>> meshes_; // por número no nome
    std::map<std::pair<const std::vector<Shard>*, size_t>, StringId> names_;
    std::vector<SceneDebris::Chunk> shown_;
    std::set<std::pair<uint32_t, uint32_t>> known_; // Entity de cada Broken já visto
};

} // namespace eng
