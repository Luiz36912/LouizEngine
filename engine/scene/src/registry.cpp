#include <engine/scene/registry.h>

#include <engine/scene/components.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace eng {

void Registry::insert(ComponentType type) {
    if (find(type.name)) throw std::logic_error("componente registrado duas vezes: " + type.name);
    if (types_.size() == kMaxTypes) throw std::logic_error("limite de tipos de componente atingido");
    types_.push_back(std::move(type));
}

const ComponentType* Registry::find(std::string_view name) const {
    const auto found = std::ranges::find(types_, name, &ComponentType::name);
    return found == types_.end() ? nullptr : &*found;
}

size_t Registry::indexOf(std::string_view name) const {
    const auto found = std::ranges::find(types_, name, &ComponentType::name);
    if (found == types_.end()) throw std::logic_error("componente não registrado: " + std::string(name));
    return static_cast<size_t>(found - types_.begin());
}

uint64_t Registry::schemaHash() const {
    uint64_t hash = types_.size();
    for (const ComponentType& type : types_) hash = hash * 31 + type.schema;
    return hash;
}

void registerSceneComponents(Registry& registry) {
    registry.add<Transform>("Transform");
    registry.add<Name>("Name");
    registry.add<Model>("Model");
    registry.add<Material>("Material");
    registry.add<Studio>("Studio");
    registry.add<Light>("Light");
    registry.add<Particles>("Particles");
    registry.add<Sound>("Sound");
    registry.add<Video>("Video");
    registry.add<Label>("Label");
    registry.add<Animation>("Animation");
    registry.add<ScriptPose>("Pose");
    registry.add<ScriptShapes>("Shapes");
    registry.add<ScriptTints>("Tints");
    registry.add<Gait>("Gait");
    registry.add<Moving>("Moving");
    registry.add<Attachment>("Attachment");
    registry.add<Seat>("Seat");
    registry.add<Seated>("Seated");
    registry.add<Feet>("Feet");
    registry.add<Gaze>("Gaze");
    registry.add<Ragdoll>("Ragdoll");
    registry.add<Breakable>("Breakable");
    registry.add<Broken>("Broken");
    registry.add<Leap>("Leap");
}

} // namespace eng
