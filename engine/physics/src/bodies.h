#pragma once
#include "jolt.h"

#include <engine/ecs/world.h>
#include <engine/physics/body.h>
#include <engine/scene_terrain/components.h>

#include <cstdint>

// O que os arquivos deste módulo sabem sobre os corpos.
namespace eng {

inline constexpr float kDensity = 100; // kg por unidade cúbica, para Body::mass = 0

// Corpos parados ficam em uma árvore à parte, que não muda a cada passo.
inline constexpr JPH::ObjectLayer kStill = 0;
inline constexpr JPH::ObjectLayer kMoving = 1;
inline constexpr JPH::ObjectLayer kRays = 2; // Body::stops "rays": parado, só para as consultas
inline constexpr JPH::ObjectLayer kClip = 3; // Body::stops "bodies": parado, os raios atravessam

inline uint64_t pack(Entity entity) { return uint64_t{entity.generation} << 32 | entity.index; }
inline Entity unpack(uint64_t data) { return {static_cast<uint32_t>(data), static_cast<uint32_t>(data >> 32)}; }

struct BodyRecord {
    Entity entity;
    uint32_t seen = 0;
    JPH::BodyID id; // inválido se o corpo tiver problema
    Body body;
    StringId model;
    uint64_t ground = 0; // revision() do terreno, nas formas "terrain" e "plants", ou do mapa, em "tiles"
    Vec3 tile;           // ShapeOrigin::tile
    ScatterRule plants;
    Vec3 balance;    // Vehicle::balance
    Transform place; // último Transform global conhecido
    float mass = 0;  // dos que têm movimento "dynamic", também em Follow
    bool dynamic = false;
    bool vehicle = false;
    bool person = false; // tem Character
    bool moving = false; // corpo cinemático com velocidade
    int calm = 0;        // passos sem se mexer, idem
    bool still = false;  // faz parte do que still() mostra
    Box bounds;          // quando passou a fazer
};

// Os corpos por Entity::index.
class BodyTable {
public:
    const BodyRecord* find(Entity entity) const {
        if (entity.index >= records.size()) return nullptr;
        const BodyRecord& record = records[entity.index];
        return record.seen != 0 && record.entity == entity && !record.id.IsInvalid() ? &record : nullptr;
    }
    const BodyRecord* of(const JPH::Body& body) const { return find(unpack(body.GetUserData())); }

    std::vector<BodyRecord> records;
};

} // namespace eng
