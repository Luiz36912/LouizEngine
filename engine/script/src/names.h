#pragma once
#include <engine/scene/registry.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace eng::script {

// Propriedades e funções de uma entidade, além dos componentes.
enum class Member : uint8_t {
    None,
    Position, Rotation, Scale, Name, Velocity, Grounded, Forward, Look, Move, Eye, Pointer, Loading, Alive, IsPlayer,
    Destroy, Push, Rotate, LookAt, Send, Down, Pressed, Play, Burst, Attach, Parent, Child, WalkTo, Stop, Walking,
    Sit, StandUp, Vehicle, Driver, Drive, Join, JointPosition, PlayFrames, Cursor,
    Shatter, Parts, PartAt, Pose, Shapes, Shape, Tint, Teleport, ShowTo,
};

// Transforma os nomes usados nos scripts em números. O Luau guarda o número junto do
// texto, então cada acesso a um campo dispensa comparar textos.
class Names {
public:
    static constexpr int16_t kUnknown = -1;

    explicit Names(const Registry& registry);

    int16_t find(std::string_view text) const;
    Member member(int name) const { return name < 0 ? Member::None : members_[static_cast<size_t>(name)]; }
    int component(int name) const { return name < 0 ? -1 : components_[static_cast<size_t>(name)]; } // -1 = não é
    const fields::Field* field(size_t component, int name) const;

private:
    int16_t insert(std::string_view text);

    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };
    std::unordered_map<std::string, int16_t, Hash, std::equal_to<>> numbers_;
    std::vector<Member> members_;                             // por nome
    std::vector<int8_t> components_;                          // por nome
    std::vector<std::vector<const fields::Field*>> fields_;   // por componente e nome
};

} // namespace eng::script
