#include "joints.h"

#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>

#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <set>

namespace eng {
namespace {

constexpr int kRetrySteps = 30; // para procurar de novo quem falta
constexpr float kMotorFrequency = 5; // do motor "position", por segundo

const StringId kHinge("hinge");
const StringId kSlider("slider");
const StringId kBall("ball");
const StringId kRope("rope");
const StringId kFixed("fixed");
const StringId kSpeed("speed");
const StringId kPosition("position");

bool shoulder(const Joint& joint) { return joint.type == kBall && joint.max > 0; } // "ball" com limites

// O que obriga a refazer a junta; o resto se ajusta nela.
bool sameShape(const Joint& a, const Joint& b) {
    return a.type == b.type && a.other == b.other && a.anchor == b.anchor && a.axis == b.axis &&
           a.otherAnchor == b.otherAnchor && a.with == b.with && shoulder(a) == shoulder(b);
}
bool limited(const Joint& joint) { return joint.min < joint.max; }

JPH::CollisionGroup::GroupID familyOf(const JPH::Body& body) {
    const JPH::CollisionGroup& group = body.GetCollisionGroup();
    return group.GetGroupFilter() ? group.GetGroupID() : 0;
}

JPH::SpringSettings springOf(const Joint& joint) {
    return {JPH::ESpringMode::FrequencyAndDamping, std::max(joint.spring, 0.0f), std::max(joint.damping, 0.0f)};
}

} // namespace

Entity findOther(World& world, Entity holder, const Joint& joint) {
    if (world.alive(joint.with)) return joint.with;
    if (joint.other.empty()) return {};
    const Vec3 from = worldTransform(world, holder).position;
    const auto inside = [&](Entity entity) { // o próprio, ou algo do mesmo corpo
        for (Entity at = holder;;) {
            if (at == entity) return true;
            const Parent* parent = world.find<Parent>(at);
            if (!parent) return false;
            at = parent->entity;
        }
    };
    Entity best;
    float nearest = std::numeric_limits<float>::max();
    world.each<const Name>([&](Entity entity, const Name& name) {
        if (name.value != joint.other || !world.has<Transform>(entity) || inside(entity)) return;
        const float distance = length(worldTransform(world, entity).position - from);
        if (distance < nearest || (distance == nearest && entity.index < best.index)) {
            nearest = distance;
            best = entity;
        }
    });
    return best;
}

class Joints::Apart final : public JPH::GroupFilter {
public:
    void add(uint32_t a, uint32_t b) { pairs_.insert(std::minmax(a, b)); }
    void remove(uint32_t a, uint32_t b) {
        const auto found = pairs_.find(std::minmax(a, b));
        if (found != pairs_.end()) pairs_.erase(found);
    }
    bool CanCollide(const JPH::CollisionGroup& a, const JPH::CollisionGroup& b) const override {
        if (a.GetGroupID() == b.GetGroupID() && a.GetGroupID() != 0) return false; // Family
        return !pairs_.contains(std::minmax(a.GetSubGroupID(), b.GetSubGroupID()));
    }

private:
    std::multiset<std::pair<uint32_t, uint32_t>> pairs_; // de BodyID::GetIndex(); duas juntas entre os mesmos contam duas vezes
};

Joints::Joints(World& world, const BodyTable& bodies, JPH::PhysicsSystem& system)
    : world_(world), bodies_(bodies), system_(system), apart_(new Apart()) {}

Joints::~Joints() {
    for (auto& [index, record] : records_) drop(record);
}

JPH::GroupFilter* Joints::groupFilter() const { return apart_; }

Entity Joints::bodyOwner(Entity entity) const {
    while (!world_.has<Body>(entity)) {
        const Parent* parent = world_.find<Parent>(entity);
        if (!parent) return {};
        entity = parent->entity;
    }
    return entity;
}

void Joints::warn(Record& record, const char* reason) {
    if (std::exchange(record.warned, true)) return;
    const Name* name = world_.find<Name>(record.holder);
    log::warn("Entidade {} \"{}\" ficou sem a junta: {}", record.holder.index, name ? name->value.text() : "", reason);
}

void Joints::synchronize() {
    ++stamp_;
    finished_.clear();
    world_.each<Joint>([&](Entity entity, Joint& joint) {
        Record& record = records_[entity.index];
        if (record.holder != entity) {
            drop(record);
            record = {};
            record.holder = entity;
        }
        record.seen = stamp_;
        update(record, joint);
    });
    std::erase_if(records_, [&](auto& entry) {
        if (entry.second.seen == stamp_) return false;
        drop(entry.second);
        return true;
    });
    for (const Entity entity : finished_) world_.remove<Joint>(entity);
}

void Joints::update(Record& record, Joint& joint) {
    if (record.toEntity && !world_.alive(record.spec.with)) { // a outra foi destruída
        finished_.push_back(record.holder);
        return;
    }
    if (record.placed && joint.other != record.spec.other && !joint.other.empty() && joint.with == record.spec.with) joint.with = {};
    if (!sameShape(joint, record.spec)) {
        drop(record);
        record.placed = record.warned = false;
        record.retryIn = 0;
    }
    const bool changed = !(joint == record.spec);
    record.spec = joint;
    if (!record.placed) {
        if (record.retryIn > 0) {
            --record.retryIn;
            return;
        }
        record.retryIn = kRetrySteps;
        joint.with = findOther(world_, record.holder, joint);
        record.spec.with = joint.with;
        record.toEntity = joint.with != Entity{};
        if (!record.toEntity && !joint.other.empty()) return warn(record, "não há entidade com o nome em \"other\"");
        place(record);
        if (!record.placed) return;
        joint.max = record.spec.max; // o comprimento inicial da corda, que a imagem também usa
    }
    if (!record.constraint) build(record);
    else if (changed) {
        tune(record);
        system_.GetBodyInterface().ActivateConstraint(record.constraint);
    }
}

// Guarda a posição atual de um em relação ao outro: é o zero da junta, mesmo que os corpos sejam refeitos.
void Joints::place(Record& record) {
    const Joint& joint = record.spec;
    record.own = bodyOwner(record.holder);
    if (record.own == Entity{}) return warn(record, "não há Body nela nem em quem a contém");
    record.other = record.toEntity ? bodyOwner(joint.with) : Entity{}; // sem corpo, é um lugar parado
    if (record.other == record.own) return warn(record, "os dois lados são o mesmo corpo");
    if (joint.type != kHinge && joint.type != kSlider && joint.type != kBall && joint.type != kRope && joint.type != kFixed)
        return warn(record, "tipo desconhecido");
    if (length(joint.axis) < 1e-4f) return warn(record, "axis não aponta para lugar nenhum");

    const Transform holder = worldTransform(world_, record.holder);
    const Vec3 point = holder.position + rotate(holder.rotation, joint.anchor * holder.scale);
    const JPH::Vec3 axis = toJolt(normalize(rotate(holder.rotation, normalize(joint.axis))));
    Vec3 far = point;
    if (joint.type == kRope) {
        const Transform base = record.toEntity ? worldTransform(world_, joint.with) : Transform{};
        far = base.position + rotate(base.rotation, joint.otherAnchor * base.scale);
    }
    const auto frame = [&](Entity owner, Vec3 at) {
        const Transform base = owner != Entity{} ? worldTransform(world_, owner) : Transform{};
        const JPH::Quat back = toJolt(base.rotation).Normalized().Conjugated();
        return Frame{back * toJolt(at - base.position), back * axis, back * axis.GetNormalizedPerpendicular()};
    };
    record.ownFrame = frame(record.own, point);
    record.otherFrame = frame(record.other, far);
    if (joint.type == kRope && joint.max <= 0) record.spec.max = std::max(length(far - point), 0.01f);
    record.placed = true;
}

void Joints::build(Record& record) {
    const BodyRecord* own = bodies_.find(record.own);
    const BodyRecord* other = record.other != Entity{} ? bodies_.find(record.other) : nullptr;
    if (!own || (record.other != Entity{} && !other)) return; // corpo com problema: já foi avisado
    if (!own->dynamic && !(other && other->dynamic)) return warn(record, "nenhum dos dois lados é \"dynamic\"");

    const JPH::BodyID ids[2] = {other ? other->id : own->id, own->id};
    const JPH::BodyLockMultiWrite lock(system_.GetBodyLockInterface(), ids, 2);
    JPH::Body& second = *lock.GetBody(1);
    JPH::Body& first = other ? *lock.GetBody(0) : JPH::Body::sFixedToWorld;
    const JPH::Vec3 a = record.otherFrame.point - (other ? first.GetShape()->GetCenterOfMass() : JPH::Vec3::sZero());
    const JPH::Vec3 b = record.ownFrame.point - second.GetShape()->GetCenterOfMass();
    const Frame& fa = record.otherFrame;
    const Frame& fb = record.ownFrame;
    const StringId type = record.spec.type;
    const auto space = JPH::EConstraintSpace::LocalToBodyCOM;
    if (type == kHinge) {
        JPH::HingeConstraintSettings settings;
        settings.mSpace = space;
        settings.mPoint1 = a, settings.mPoint2 = b;
        settings.mHingeAxis1 = fa.axis, settings.mHingeAxis2 = fb.axis;
        settings.mNormalAxis1 = fa.normal, settings.mNormalAxis2 = fb.normal;
        record.constraint = settings.Create(first, second);
    } else if (type == kSlider) {
        JPH::SliderConstraintSettings settings;
        settings.mSpace = space;
        settings.mPoint1 = a, settings.mPoint2 = b;
        settings.mSliderAxis1 = fa.axis, settings.mSliderAxis2 = fb.axis;
        settings.mNormalAxis1 = fa.normal, settings.mNormalAxis2 = fb.normal;
        record.constraint = settings.Create(first, second);
    } else if (shoulder(record.spec)) {
        JPH::SwingTwistConstraintSettings settings;
        settings.mSpace = space;
        settings.mPosition1 = a, settings.mPosition2 = b;
        settings.mTwistAxis1 = fa.axis, settings.mTwistAxis2 = fb.axis;
        settings.mPlaneAxis1 = fa.normal, settings.mPlaneAxis2 = fb.normal;
        record.constraint = settings.Create(first, second); // tune() ajusta os limites
    } else if (type == kBall) {
        JPH::PointConstraintSettings settings;
        settings.mSpace = space;
        settings.mPoint1 = a, settings.mPoint2 = b;
        record.constraint = settings.Create(first, second);
    } else if (type == kRope) {
        JPH::DistanceConstraintSettings settings;
        settings.mSpace = space;
        settings.mPoint1 = a, settings.mPoint2 = b;
        settings.mMinDistance = 0, settings.mMaxDistance = 1; // tune() ajusta
        record.constraint = settings.Create(first, second);
    } else {
        JPH::FixedConstraintSettings settings;
        settings.mSpace = space;
        settings.mPoint1 = a, settings.mPoint2 = b;
        settings.mAxisX1 = fa.axis, settings.mAxisX2 = fb.axis;
        settings.mAxisY1 = fa.normal, settings.mAxisY2 = fb.normal;
        record.constraint = settings.Create(first, second);
    }
    record.ownBody = own->id;
    record.otherBody = other ? other->id : JPH::BodyID();
    if (other && !record.spec.collide) {
        apart_->add(ids[0].GetIndex(), ids[1].GetIndex());
        first.SetCollisionGroup({apart_, familyOf(first), ids[0].GetIndex()});
        second.SetCollisionGroup({apart_, familyOf(second), ids[1].GetIndex()});
    }
    tune(record);
    system_.AddConstraint(record.constraint);
    if (own->dynamic) system_.GetBodyInterfaceNoLock().ActivateBody(own->id);
    if (other && other->dynamic) system_.GetBodyInterfaceNoLock().ActivateBody(other->id);
}

void Joints::tune(Record& record) {
    const Joint& joint = record.spec;
    const JPH::EMotorState motor = joint.motor == kSpeed      ? JPH::EMotorState::Velocity
                                   : joint.motor == kPosition ? JPH::EMotorState::Position
                                                              : JPH::EMotorState::Off;
    JPH::MotorSettings strength(kMotorFrequency, 1);
    const float force = joint.force > 0 ? joint.force : std::numeric_limits<float>::max();
    strength.SetForceLimit(force);
    strength.SetTorqueLimit(force);
    if (joint.type == kHinge) {
        auto& hinge = static_cast<JPH::HingeConstraint&>(*record.constraint);
        constexpr float kHalf = std::numbers::pi_v<float>;
        const bool limits = limited(joint);
        hinge.SetLimits(limits ? std::clamp(radians(joint.min), -kHalf, 0.0f) : -kHalf,
                        limits ? std::clamp(radians(joint.max), 0.0f, kHalf) : kHalf);
        hinge.SetLimitsSpringSettings(springOf(joint));
        hinge.SetMaxFrictionTorque(std::max(joint.friction, 0.0f));
        hinge.GetMotorSettings() = strength;
        hinge.SetMotorState(motor);
        hinge.SetTargetAngularVelocity(radians(joint.goal));
        hinge.SetTargetAngle(radians(joint.goal));
    } else if (joint.type == kSlider) {
        auto& slider = static_cast<JPH::SliderConstraint&>(*record.constraint);
        constexpr float kFar = std::numeric_limits<float>::max();
        const bool limits = limited(joint);
        slider.SetLimits(limits ? std::min(joint.min, 0.0f) : -kFar, limits ? std::max(joint.max, 0.0f) : kFar);
        slider.SetLimitsSpringSettings(springOf(joint));
        slider.SetMaxFrictionForce(std::max(joint.friction, 0.0f));
        slider.GetMotorSettings() = strength;
        slider.SetMotorState(motor);
        slider.SetTargetVelocity(joint.goal);
        slider.SetTargetPosition(joint.goal);
    } else if (shoulder(joint)) {
        auto& ball = static_cast<JPH::SwingTwistConstraint&>(*record.constraint);
        const float cone = radians(std::clamp(joint.max, 0.0f, 180.0f));
        const float twist = radians(std::clamp(joint.twist, 0.0f, 180.0f));
        ball.SetNormalHalfConeAngle(cone);
        ball.SetPlaneHalfConeAngle(cone);
        ball.SetTwistMinAngle(-twist);
        ball.SetTwistMaxAngle(twist);
        ball.SetMaxFrictionTorque(std::max(joint.friction, 0.0f));
    } else if (joint.type == kRope) {
        auto& rope = static_cast<JPH::DistanceConstraint&>(*record.constraint);
        const float longest = std::max(joint.max, 0.01f);
        rope.SetDistance(std::clamp(joint.min, 0.0f, longest), longest);
        rope.SetLimitsSpringSettings(springOf(joint));
    }
}

void Joints::drop(Record& record) {
    if (!record.constraint) return;
    system_.RemoveConstraint(record.constraint);
    if (!record.otherBody.IsInvalid() && !record.spec.collide) apart_->remove(record.otherBody.GetIndex(), record.ownBody.GetIndex());
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    for (const JPH::BodyID id : {record.ownBody, record.otherBody}) // quem estava pendurado cai
        if (!id.IsInvalid() && bodies.IsAdded(id) && bodies.GetMotionType(id) == JPH::EMotionType::Dynamic) bodies.ActivateBody(id);
    record.constraint = nullptr;
    record.ownBody = record.otherBody = JPH::BodyID();
}

void Joints::release(JPH::BodyID body) {
    for (auto& [index, record] : records_)
        if (record.ownBody == body || record.otherBody == body) drop(record);
}

void Joints::afterStep(float seconds) {
    for (auto& [index, record] : records_) {
        const Joint& joint = record.spec;
        if (!record.constraint || joint.breakForce <= 0) continue;
        const JPH::TwoBodyConstraint& constraint = *record.constraint;
        float impulse = 0;
        if (joint.type == kHinge) impulse = static_cast<const JPH::HingeConstraint&>(constraint).GetTotalLambdaPosition().Length();
        else if (shoulder(joint)) impulse = static_cast<const JPH::SwingTwistConstraint&>(constraint).GetTotalLambdaPosition().Length();
        else if (joint.type == kBall) impulse = static_cast<const JPH::PointConstraint&>(constraint).GetTotalLambdaPosition().Length();
        else if (joint.type == kFixed) impulse = static_cast<const JPH::FixedConstraint&>(constraint).GetTotalLambdaPosition().Length();
        else if (joint.type == kRope) impulse = std::abs(static_cast<const JPH::DistanceConstraint&>(constraint).GetTotalLambdaPosition());
        else {
            const auto& slider = static_cast<const JPH::SliderConstraint&>(constraint);
            const JPH::Vector<2> side = slider.GetTotalLambdaPosition();
            impulse = std::hypot(side[0], side[1], slider.GetTotalLambdaPositionLimits());
        }
        if (impulse / seconds <= joint.breakForce) continue;
        broken_.push_back(record.holder);
        drop(record);
        record.placed = false;
        world_.remove<Joint>(record.holder);
    }
}

std::optional<float> Joints::position(Entity holder) const {
    const auto found = records_.find(holder.index);
    if (found == records_.end() || found->second.holder != holder || !found->second.constraint) return std::nullopt;
    const Record& record = found->second;
    const JPH::TwoBodyConstraint& constraint = *record.constraint;
    if (record.spec.type == kHinge)
        return static_cast<const JPH::HingeConstraint&>(constraint).GetCurrentAngle() / radians(1);
    if (record.spec.type == kSlider) return static_cast<const JPH::SliderConstraint&>(constraint).GetCurrentPosition();
    if (record.spec.type != kRope) return std::nullopt;
    const JPH::RVec3 a = constraint.GetBody1()->GetCenterOfMassTransform() * constraint.GetConstraintToBody1Matrix().GetTranslation();
    const JPH::RVec3 b = constraint.GetBody2()->GetCenterOfMassTransform() * constraint.GetConstraintToBody2Matrix().GetTranslation();
    return (b - a).Length();
}

} // namespace eng
