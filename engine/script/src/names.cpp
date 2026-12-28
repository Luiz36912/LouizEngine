#include "names.h"

#include <array>
#include <utility>

namespace eng::script {
namespace {

constexpr std::array kMembers{
    std::pair{"position", Member::Position}, std::pair{"rotation", Member::Rotation},
    std::pair{"scale", Member::Scale},       std::pair{"name", Member::Name},
    std::pair{"velocity", Member::Velocity}, std::pair{"grounded", Member::Grounded},
    std::pair{"forward", Member::Forward},   std::pair{"look", Member::Look},
    std::pair{"move", Member::Move},         std::pair{"alive", Member::Alive},
    std::pair{"isPlayer", Member::IsPlayer}, std::pair{"destroy", Member::Destroy},
    std::pair{"push", Member::Push},         std::pair{"rotate", Member::Rotate},
    std::pair{"lookAt", Member::LookAt},     std::pair{"send", Member::Send},
    std::pair{"eye", Member::Eye},           std::pair{"pointer", Member::Pointer},
    std::pair{"play", Member::Play},         std::pair{"attach", Member::Attach},
    std::pair{"down", Member::Down},         std::pair{"pressed", Member::Pressed},
    std::pair{"burst", Member::Burst},       std::pair{"parent", Member::Parent},
    std::pair{"child", Member::Child},       std::pair{"walkTo", Member::WalkTo},
    std::pair{"stop", Member::Stop},         std::pair{"walking", Member::Walking},
    std::pair{"sit", Member::Sit},           std::pair{"standUp", Member::StandUp},
    std::pair{"vehicle", Member::Vehicle},   std::pair{"driver", Member::Driver},
    std::pair{"drive", Member::Drive},       std::pair{"join", Member::Join},
    std::pair{"jointPosition", Member::JointPosition}, std::pair{"playFrames", Member::PlayFrames},
    std::pair{"cursor", Member::Cursor},     std::pair{"shatter", Member::Shatter},
    std::pair{"parts", Member::Parts},       std::pair{"partAt", Member::PartAt},
    std::pair{"loading", Member::Loading},   std::pair{"teleport", Member::Teleport},
    std::pair{"showTo", Member::ShowTo},     std::pair{"pose", Member::Pose},
    std::pair{"shapes", Member::Shapes},     std::pair{"shape", Member::Shape},
    std::pair{"tint", Member::Tint},
};

} // namespace

Names::Names(const Registry& registry) {
    for (const auto& [text, member] : kMembers) members_[static_cast<size_t>(insert(text))] = member;
    const auto& types = registry.types();
    for (size_t i = 0; i < types.size(); ++i) {
        components_[static_cast<size_t>(insert(types[i].name))] = static_cast<int8_t>(i);
        for (const fields::Field& field : types[i].fields) insert(field.name);
    }
    for (const ComponentType& type : types) {
        auto& byName = fields_.emplace_back(members_.size());
        for (const fields::Field& field : type.fields) byName[static_cast<size_t>(find(field.name))] = &field;
    }
}

int16_t Names::insert(std::string_view text) {
    const auto [entry, added] = numbers_.try_emplace(std::string(text), static_cast<int16_t>(numbers_.size()));
    if (added) {
        members_.push_back(Member::None);
        components_.push_back(-1);
    }
    return entry->second;
}

int16_t Names::find(std::string_view text) const {
    const auto found = numbers_.find(text);
    return found == numbers_.end() ? kUnknown : found->second;
}

const fields::Field* Names::field(size_t component, int name) const {
    return name < 0 ? nullptr : fields_[component][static_cast<size_t>(name)];
}

} // namespace eng::script
