#pragma once
#include <engine/physics/physics_world.h>
#include <engine/ragdoll/ragdoll_plan.h>
#include <engine/scene_animation/scene_animation.h>

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace eng {

// Os bonecos moles: criam suas partes em um mundo de física e devolvem a pose.
class LimpBodies {
public:
    using Plans = std::function<const RagdollPlan*(StringId model)>;
    LimpBodies(World& bodies, PhysicsWorld& physics, Plans plans) : bodies_(bodies), physics_(physics), plans_(std::move(plans)) {}

    void start(World& world, SceneAnimation& animation); // quem acabou de ganhar Ragdoll
    void beforeStep();
    void present(const World& world, SceneAnimation& animation, float alpha, float seconds); // alpha: fração do próximo passo
    void addAreas(std::vector<Box>& areas) const;
    void wake();
    void clear();
    bool empty() const { return people_.empty(); }
    size_t partCount() const;

private:
    struct Part {
        Entity entity;
        Transform before; // no passo anterior
    };
    struct Person {
        Entity source;
        StringId model;
        const RagdollPlan* plan = nullptr;
        std::vector<Part> parts;
        std::vector<Mat3x4> frozen; // cada nó em relação ao pai, quando caiu
        std::vector<int> parents;
        Vec3 anchor;  // da primeira parte, no espaço do modelo, quando caiu
        float size = 1;
        Vec3 shift;   // quanto o corpo já se afastou da entidade
        float leaving = -1; // segundos desde que o Ragdoll saiu; -1 = ainda tem
        std::vector<Mat3x4> shown;
    };

    void begin(World& world, SceneAnimation& animation, Entity entity, const Ragdoll& ragdoll, const RagdollPlan& plan);
    void drop(Person& person);

    World& bodies_;
    PhysicsWorld& physics_;
    Plans plans_;
    std::map<uint32_t, Person> people_; // por Entity::index
    uint32_t families_ = 0;
};

} // namespace eng
