#include <engine/scene/audience.h>
#include <engine/scene/components.h>

#include <algorithm>

namespace eng {
namespace {

constexpr int kMaxDepth = 64; // presas umas às outras em círculo

// De quem ela depende: de quem está em volta dela ou de quem a leva. Inválida se de ninguém.
Entity above(const World& world, Entity entity) {
    if (const Parent* parent = world.find<Parent>(entity)) return parent->entity;
    const Attachment* attachment = world.find<Attachment>(entity);
    return attachment ? attachment->owner : Entity{};
}

const Audience* audienceOf(const World& world, Entity entity) {
    const Audience* audience = world.find<Audience>(entity);
    return audience && !audience->part ? audience : nullptr;
}

} // namespace

bool Audience::has(Entity person) const { return std::ranges::find(people, person) != people.end(); }

bool seenBy(const World& world, Entity entity, Entity person) {
    for (int depth = 0; depth < kMaxDepth && world.alive(entity); ++depth, entity = above(world, entity)) {
        if (entity == person) return true;
        if (const Audience* audience = audienceOf(world, entity); audience && !audience->has(person)) return false;
    }
    return true;
}

bool limited(const World& world, Entity entity) {
    for (int depth = 0; depth < kMaxDepth && world.alive(entity); ++depth, entity = above(world, entity))
        if (audienceOf(world, entity)) return true;
    return false;
}

} // namespace eng
