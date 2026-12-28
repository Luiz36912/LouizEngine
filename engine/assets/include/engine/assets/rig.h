#pragma once
#include <engine/core/math.h>
#include <engine/core/string_id.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Esqueleto e animações de um modelo.
namespace eng {

struct NodePose { // relativa ao nó pai
    Vec3 position;
    Quat rotation;
    Vec3 scale{1, 1, 1};
};

struct RigNode {
    StringId name;
    int parent = -1; // sempre antes dos filhos na lista
    NodePose rest;   // sem animação nenhuma
};

// O que os vértices seguem: a matriz do nó vezes inverseBind.
struct Bone {
    uint32_t node = 0;
    Mat3x4 inverseBind;
};

// Valores de uma parte de um nó ao longo do tempo, em linha reta entre eles.
struct ClipTrack {
    enum class Target : uint8_t { Position, Rotation, Scale };

    uint32_t node = 0;
    Target target = Target::Position;
    bool step = false; // salta de um valor ao outro
    std::vector<float> times; // crescentes, nunca vazio
    std::vector<Vec4> values; // rotações vizinhas já estão no mesmo lado da esfera
};

struct Clip {
    StringId name;
    float seconds = 0;
    std::vector<ClipTrack> tracks;
};

// Uma forma da malha (morph target), como um rosto que sorri. As de mesmo nome em malhas diferentes do modelo são uma só.
struct Shape {
    StringId name;
    float rest = 0; // o peso dela no arquivo
};
inline constexpr size_t kMaxShapes = 64; // por modelo; as outras ficam de fora

struct Rig {
    std::vector<RigNode> nodes;
    std::vector<Bone> bones;
    std::vector<Clip> clips;
    std::vector<Shape> shapes;

    int findNode(StringId name) const; // -1 se não houver
    int findClip(StringId name) const; // idem
    int findShape(StringId name) const;
};

// Matriz de cada nó no espaço do modelo, a partir das poses relativas aos pais.
void placeNodes(const Rig& rig, std::span<const NodePose> poses, std::span<Mat3x4> nodes);
// Matriz de cada osso, para mover os vértices.
void placeBones(const Rig& rig, std::span<const Mat3x4> nodes, std::span<Mat3x4> bones);
std::vector<Mat3x4> restBones(const Rig& rig);

} // namespace eng
