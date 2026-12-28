#pragma once
#include <engine/core/math.h>

#include <array>
#include <cstdint>
#include <span>

namespace eng {

// Planos (normal unitária em xyz, distância em w) apontando para dentro do volume.
using CullPlanes = std::array<Vec4, 5>;

CullPlanes cameraPlanes(const Mat4& viewProjection); // laterais + plano próximo
CullPlanes shadowPlanes(const Mat4& viewProjection); // laterais + plano distante: o que
                                                     // está entre o sol e o volume projeta sombra

// Escreve em visible, em ordem, os índices das esferas (centro, raio) que tocam o
// volume e devolve quantos são. visible deve comportar todas.
uint32_t cull(std::span<const Vec4> spheres, const CullPlanes& planes, uint32_t* visible);

} // namespace eng
