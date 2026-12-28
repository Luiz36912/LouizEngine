#pragma once
#include "bodies.h"
#include "jolt.h"

#include <engine/physics/joint.h>

#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>

#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace eng {

// Mantém uma junta da Jolt para cada componente Joint.
class Joints {
public:
    Joints(World& world, const BodyTable& bodies, JPH::PhysicsSystem& system);
    ~Joints();
    Joints(const Joints&) = delete;
    Joints& operator=(const Joints&) = delete;

    JPH::GroupFilter* groupFilter() const; // dos corpos com Family
    void synchronize(); // depois dos corpos
    void release(JPH::BodyID body); // antes de o corpo ser destruído
    void afterStep(float seconds); // rompe as que sofreram força demais

    std::optional<float> position(Entity holder) const; // graus ou unidades, a partir do zero
    std::vector<Entity> takeBroken() { return std::exchange(broken_, {}); }

private:
    struct Frame { // em relação ao corpo, sem escala; ou à cena
        JPH::Vec3 point;
        JPH::Vec3 axis;
        JPH::Vec3 normal;
    };
    struct Record {
        Entity holder;
        Joint spec;
        Entity own, other; // donos dos corpos; other inválida = a cena
        Frame ownFrame, otherFrame;
        bool placed = false; // os dois acima valem
        bool toEntity = false; // some junto com a outra
        JPH::BodyID ownBody, otherBody;
        JPH::Ref<JPH::TwoBodyConstraint> constraint;
        uint32_t seen = 0;
        int retryIn = 0;
        bool warned = false;
    };

    class Apart; // quem está ligado não se barra

    void update(Record& record, Joint& joint);
    void place(Record& record);
    void build(Record& record);
    void tune(Record& record);
    void drop(Record& record);
    void warn(Record& record, const char* reason);
    Entity bodyOwner(Entity entity) const; // ela ou o ancestral mais próximo com corpo

    World& world_;
    const BodyTable& bodies_;
    JPH::PhysicsSystem& system_;
    JPH::Ref<Apart> apart_;
    std::map<uint32_t, Record> records_; // por Entity::index de quem tem o componente; em ordem, para repetir igual
    std::vector<Entity> broken_;
    std::vector<Entity> finished_;
    uint32_t stamp_ = 0;
};

} // namespace eng
