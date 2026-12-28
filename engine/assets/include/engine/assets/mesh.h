#pragma once
#include <engine/core/math.h>

#include <cstdint>
#include <vector>

namespace eng {

// Mesmo layout em shaders/frame.slangh.
struct Vertex {
    Vec3 position;
    uint32_t normal = 0; // packNormal()
    float u = 0, v = 0;  // (0, 0) no canto superior esquerdo da textura
};
static_assert(sizeof(Vertex) == 24);

uint32_t packNormal(Vec3 unitNormal);
Vec3 unpackNormal(uint32_t packed); // quase unitária

// Ossos que um vértice segue. Mesmo layout em shaders/frame.slangh.
struct SkinVertex {
    uint16_t bones[4]{};
    uint8_t weights[4]{255, 0, 0, 0}; // somam 255
};
static_assert(sizeof(SkinVertex) == 12);

// Quanto um vértice muda em uma forma inteira (morph target). Mesmo layout em shaders/frame.slangh.
struct ShapeVertex {
    Vec3 position;
    uint32_t normal = 0; // packNormalChange()
};
static_assert(sizeof(ShapeVertex) == 16);

uint32_t packNormalChange(Vec3 change); // a diferença entre duas normais: até 2 em cada eixo
Vec3 unpackNormalChange(uint32_t packed);

// Triângulos com face frontal em sentido anti-horário.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

MeshData makeCube(); // lado 1, centrado na origem, textura inteira em cada face

} // namespace eng
