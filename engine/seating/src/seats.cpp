#include <engine/seating/seats.h>

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace eng {
namespace {

Quat upright(Quat rotation) {
    const Vec3 front = rotate(rotation, {0, 0, -1});
    return axisAngle({0, 1, 0}, std::atan2(-front.x, -front.z));
}

} // namespace

Transform seatedPlace(const Transform& carrier, const Seated& seated, Vec3 scale) {
    return {carrier.position + rotate(carrier.rotation, seated.position), normalize(carrier.rotation * seated.rotation), scale};
}

Entity Seats::carrierOf(Entity seat) const {
    Entity best;
    for (Entity at = seat;;) {
        if (world_.has<Vehicle>(at)) return at;
        if (world_.has<Networked>(at)) best = at; // o mais de fora que os jogadores conhecem
        const Parent* parent = world_.find<Parent>(at);
        if (!parent) return best;
        at = parent->entity;
    }
}

Entity Seats::occupant(Entity seat) {
    Entity found;
    world_.each<const Seated>([&](Entity person, const Seated& seated) {
        if (seated.seat == seat) found = person;
    });
    return found;
}

Entity Seats::driver(Entity vehicle) {
    Entity found;
    world_.each<const Seated>([&](Entity person, const Seated& seated) {
        if (seated.driver && seated.carrier == vehicle) found = person;
    });
    return found;
}

bool Seats::sit(Entity person, Entity target) {
    Entity seat;
    bool drives = false;
    for (const Entity entity : treeOf(world_, target)) {
        const Seat* candidate = world_.find<Seat>(entity);
        if (!candidate || (seat != Entity{} && (drives || !candidate->driver)) || occupant(entity) != Entity{}) continue;
        seat = entity;
        drives = candidate->driver;
    }
    if (seat == Entity{}) return false;
    if (world_.has<Seated>(person)) leave(person, true);

    const Entity carrier = carrierOf(seat);
    const Transform place = worldTransform(world_, seat);
    const Transform base = carrier != Entity{} ? worldTransform(world_, carrier) : Transform{};
    const Quat back = inverse(base.rotation);
    Seated seated;
    if (const Networked* networked = carrier != Entity{} ? world_.find<Networked>(carrier) : nullptr) seated.target = networked->id;
    seated.position = rotate(back, place.position - base.position);
    seated.rotation = normalize(back * place.rotation);
    seated.driver = drives && carrier != Entity{} && world_.has<Vehicle>(carrier);
    seated.carrier = carrier;
    seated.seat = seat;
    if (seated.driver) physics_.drive(carrier, {.gas = 0, .steer = 0, .handbrake = false, .parked = false});
    if (Motion* motion = world_.find<Motion>(person)) *motion = {.velocity = {}, .grounded = true, .ride = {}};
    world_.add<Seated>(person, seated);
    world_.add<Moving>(person, {.speed = 0, .grounded = true, .seated = true});
    changes_.push_back({person, seat, carrier, true});
    return true;
}

void Seats::leave(Entity person, bool exists) {
    const Seated seated = world_.get<Seated>(person);
    if (seated.driver && world_.alive(seated.carrier)) physics_.drive(seated.carrier, {});
    if (exists) changes_.push_back({person, seated.seat, seated.carrier, false});
    world_.remove<Seated>(person);
    world_.add<Moving>(person);
}

void Seats::forget(Entity person) {
    if (world_.has<Seated>(person)) leave(person, false);
}

void Seats::standUp(Entity person) {
    const Seated* seated = world_.find<Seated>(person);
    if (!seated) return;
    const Transform place = exitPlace(person, *seated);
    leave(person, true);
    world_.get<Transform>(person) = place;
}

// Do lado pedido; se não couber, do outro, atrás, na frente ou em cima.
Transform Seats::exitPlace(Entity person, const Seated& seated) const {
    const Transform now = world_.get<Transform>(person);
    const Quat facing = upright(now.rotation);
    const Transform standing{now.position, facing, now.scale};
    const Character* character = world_.find<Character>(person);
    const Seat* seat = world_.alive(seated.seat) ? world_.find<Seat>(seated.seat) : nullptr;
    if (!character || !seat) return standing;

    const CharacterShape shape{std::max(character->radius, 0.05f), std::max(character->height, character->radius * 2)};
    const Vec3 exit = seat->exit;
    const float reach = std::max(std::hypot(exit.x, exit.z), 1.0f);
    const Vec3 options[]{exit, {-exit.x, exit.y, exit.z}, {0, exit.y, reach * 1.8f}, {0, exit.y, -reach * 1.8f}, {exit.x * 1.6f, exit.y, exit.z}};
    for (const Vec3 option : options) {
        Vec3 at = now.position + rotate(facing, option);
        const Vec3 path = at - now.position;
        if (length(path) < 1e-3f || physics_.raycast(now.position, path, seated.carrier)) continue; // há uma parede no meio
        constexpr float kAbove = 1, kBelow = 4;
        if (const auto ground = physics_.raycast(at + Vec3{0, kAbove, 0}, {0, -(kAbove + kBelow), 0}))
            at.y = ground->position.y + shape.height * 0.5f + 0.05f;
        if (physics_.fits(shape, at)) return {at, facing, now.scale};
    }
    for (float up = shape.height * 0.5f; up < shape.height * 3; up += 0.5f)
        if (physics_.fits(shape, now.position + Vec3{0, up, 0})) return {now.position + Vec3{0, up, 0}, facing, now.scale};
    return standing;
}

void Seats::use(Entity person) {
    if (world_.has<Seated>(person)) return standUp(person);
    const Vec3 from = world_.get<Transform>(person).position;
    Entity best;
    float nearest = 0;
    world_.each<const Seat>([&](Entity entity, const Seat& seat) {
        const float distance = length(worldTransform(world_, entity).position - from);
        if (distance > seat.reach || (best != Entity{} && distance >= nearest) || occupant(entity) != Entity{}) return;
        best = entity;
        nearest = distance;
    });
    if (best == Entity{}) return;
    // Por qualquer lado que se entre, o volante livre vem primeiro.
    if (const Entity carrier = carrierOf(best); carrier != Entity{} && world_.has<Vehicle>(carrier))
        for (const Entity entity : treeOf(world_, carrier))
            if (const Seat* seat = world_.find<Seat>(entity); seat && seat->driver && seat->reach > 0 && occupant(entity) == Entity{}) best = entity;
    sit(person, best);
}

void Seats::follow() {
    std::vector<Entity> lost;
    world_.each<Seated, Transform>([&](Entity person, Seated& seated, Transform& transform) {
        if (!world_.alive(seated.seat) || (seated.carrier != Entity{} && !world_.alive(seated.carrier))) {
            lost.push_back(person);
            return;
        }
        if (seated.target == 0 && seated.carrier != Entity{}) // o número vem depois de a entidade surgir
            if (const Networked* networked = world_.find<Networked>(seated.carrier)) seated.target = networked->id;
        const Transform base = seated.carrier != Entity{} ? worldTransform(world_, seated.carrier) : Transform{};
        transform = seatedPlace(base, seated, transform.scale);
    });
    for (const Entity person : lost) standUp(person); // o que o levava não existe mais
}

} // namespace eng
