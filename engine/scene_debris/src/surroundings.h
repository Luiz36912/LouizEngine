#pragma once
#include <engine/physics/physics_world.h>

#include <cstdint>
#include <map>
#include <span>

namespace eng {

// Copia para outro mundo os corpos da partida que estão em certas áreas, e os mantém no lugar.
class Surroundings {
public:
    explicit Surroundings(World& copy) : copy_(copy) {}

    // Devolve true se algo que servia de apoio sumiu.
    bool refresh(World& world, const PhysicsWorld& physics, std::span<const Box> areas);
    void follow(const World& world); // acompanha os que se movem
    void clear();
    size_t size() const { return copies_.size(); }

private:
    struct Copy {
        Entity source;
        Entity entity;
        Entity ground; // cópia do terreno de que as plantas dependem
        uint32_t seen = 0;
    };
    void add(World& world, Entity source);
    void remove(const Copy& copy);

    World& copy_;
    std::map<uint32_t, Copy> copies_; // por Entity::index da partida
    uint32_t stamp_ = 0;
};

} // namespace eng
