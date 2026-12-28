#include <engine/physics/character.h>

#include <engine/physics/body.h>
#include <engine/physics/joint.h>
#include <engine/physics/vehicle.h>

namespace eng {

Body bodyFor(const Character& character, Vec3 scale) {
    Body body;
    body.motion = StringId("kinematic");
    body.shape = StringId("capsule");
    body.size = {character.radius * 2 / scale.x, character.height / scale.y, character.radius * 2 / scale.z};
    return body;
}

void registerPhysicsComponents(Registry& registry) {
    registry.add<Body>("Body");
    registry.add<Character>("Character");
    registry.add<Joint>("Joint");
    registry.add<Vehicle>("Vehicle");
    registry.add<Wheel>("Wheel");
    registry.add<Driving>("Driving");
}

} // namespace eng
