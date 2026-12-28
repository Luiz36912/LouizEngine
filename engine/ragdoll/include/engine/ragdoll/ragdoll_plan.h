#pragma once
#include <engine/animation/pose.h>
#include <engine/assets/mesh.h>
#include <engine/assets/rig.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// Caixa dos vértices que seguem cada osso, no espaço do nó dele; por Rig::nodes. Vazia = nenhum.
class RigBoxes {
public:
    explicit RigBoxes(const Rig& rig) : boxes_(rig.nodes.size()) {}
    void add(const Rig& rig, std::span<const Vertex> vertices, std::span<const SkinVertex> skin);
    const std::vector<std::optional<Box>>& boxes() const { return boxes_; }

private:
    std::vector<std::optional<Box>> boxes_;
};

// Uma parte do boneco: uma caixa que leva consigo um nó.
struct RagdollPart {
    uint32_t node = 0;
    int parent = -1; // em RagdollPlan::parts, sempre antes; -1 só na primeira
    Vec3 center;     // da caixa, em relação ao nó, sem a escala dele
    Vec3 size;       // no tamanho do modelo
    float share = 0; // da massa total
    Vec3 axis{0, 1, 0}; // em relação ao nó: a junta fica na origem dele, e axis vai até o meio da caixa
    float cone = 45; // graus que axis pode se inclinar a partir da pose neutra
    float twist = 25; // graus que pode torcer para cada lado
};

struct RagdollPlan {
    std::vector<RagdollPart> parts; // vazio: o modelo não serve
    std::vector<Mat3x4> neutral;    // cada nó no espaço do modelo, com as juntas no meio do que alcançam
};

// Os limites de cada junta saem das animações do modelo: ela pode tudo que alguma delas faz, e um pouco mais.
RagdollPlan planRagdoll(const Rig& rig, const RigBoxes& boxes);

} // namespace eng
