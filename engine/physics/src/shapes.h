#pragma once
#include "jolt.h"

#include <engine/physics/physics_world.h>
#include <engine/scene_terrain/components.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <deque>
#include <map>
#include <mutex>
#include <utility>

namespace eng {

// De onde vêm as formas que não são medidas pelo Body.
struct ShapeOrigin {
    StringId model;
    TerrainPtr terrain; // só nas formas "terrain" e "plants", que ficam no lugar do terreno, sem giro nem escala
    ScatterRule plants;
    TilesPtr tiles; // só na forma "tiles"
    Vec3 tile;      // tamanho de cada bloco, sem a escala
    bool operator==(const ShapeOrigin&) const = default;
};

inline bool onTerrain(const Body& body) { return body.shape == StringId("terrain") || body.shape == StringId("plants"); }

// Os blocos que só barram por cima têm este número em JPH::Shape::GetSubShapeUserData().
inline constexpr uint64_t kPlatformShape = 1;

// Cria as formas de colisão e reaproveita as malhas já carregadas.
class Shapes {
public:
    explicit Shapes(PhysicsWorld::MeshSource meshes) : meshes_(std::move(meshes)) {}

    // Lança std::runtime_error se o corpo for inválido. Vazia se ele não ocupa lugar nenhum, como uma floresta sem árvores.
    JPH::ShapeRefC create(const Body& body, const ShapeOrigin& origin, Vec3 scale);
    // Adianta o que demora, para create() com os mesmos valores. De qualquer linha de execução.
    void prepare(const Body& body, const ShapeOrigin& origin, Vec3 scale);

private:
    struct Prepared {
        Body body;
        ShapeOrigin origin;
        Vec3 scale;
        JPH::ShapeRefC shape;
    };
    static JPH::ShapeRefC single(const Body& body, const ShapeOrigin& origin, Vec3 scale); // terreno, plantas ou blocos
    JPH::ShapeRefC meshShape(StringId asset, bool convex);
    static JPH::ShapeRefC meshFrom(const MeshData& mesh, bool convex);

    PhysicsWorld::MeshSource meshes_;
    std::mutex mutex_; // dos dois seguintes; nunca preso enquanto se calcula uma forma
    std::map<std::pair<uint32_t, bool>, JPH::ShapeRefC> cache_; // (StringId::value, convexa); vazia = inválida
    std::deque<Prepared> prepared_; // formas que só servem a um corpo
};

} // namespace eng
