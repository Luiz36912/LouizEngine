#include "cascades.h"

#include <algorithm>
#include <cmath>

namespace eng {
namespace {

Mat4 sunRotation(Vec3 toSun) { return lookTo({}, -toSun, std::abs(toSun.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}); }

// Mover em texels inteiros evita que a borda da sombra trema com a câmera.
Cascade around(const Mat4& rotation, Vec3 center, float radius, float farDepth, uint32_t resolution) {
    const float texel = 2 * radius / static_cast<float>(resolution);
    const Vec4 light = rotation * toVec4(center, 1);
    Mat4 view = rotation;
    view.columns[3] = {-std::floor(light.x / texel) * texel, -std::floor(light.y / texel) * texel, -light.z, 1};
    return {orthographic(radius, radius, -radius, radius) * view, farDepth, texel};
}

} // namespace

Cascade wideCascade(Vec3 center, float radius, Vec3 toSun, uint32_t resolution) {
    return around(sunRotation(toSun), center, radius, radius, resolution);
}

std::array<Cascade, kCascadeCount> computeCascades(const Camera& camera, float aspect, Vec3 toSun, float distance,
                                                   uint32_t resolution) {
    constexpr float kLogarithmic = 0.8f; // 0 = faixas iguais, 1 = crescimento logarítmico
    constexpr float kPadding = 1.01f;    // folga para o filtro e o encaixe em texels

    const float tanY = std::tan(camera.fovY * 0.5f);
    const float diagonal = tanY * tanY * (1 + aspect * aspect); // (meia diagonal / distância)²
    const Mat4 rotation = sunRotation(toSun);

    std::array<Cascade, kCascadeCount> cascades;
    // Nas câmeras retas, as faixas são iguais e ficam em volta do plano observado.
    const float start = camera.isFlat() ? std::max(camera.focus - distance * 0.5f, camera.nearPlane) : camera.nearPlane;
    const float end = camera.isFlat() ? start + distance : distance;
    float sliceNear = start;
    for (uint32_t i = 0; i < kCascadeCount; ++i) {
        const float t = static_cast<float>(i + 1) / kCascadeCount;
        const float logarithmic = start * std::pow(end / start, t);
        const float uniform = start + (end - start) * t;
        const float sliceFar = uniform + (logarithmic - uniform) * kLogarithmic;

        // Menor esfera que contém a faixa. O tamanho não muda quando a câmera gira.
        const float center = std::min(sliceFar, (sliceNear + sliceFar) * 0.5f * (1 + diagonal));
        const float toFar = sliceFar - center;
        const float radius = std::sqrt(toFar * toFar + sliceFar * sliceFar * diagonal) * kPadding;

        cascades[i] = around(rotation, camera.position + camera.forward() * center, radius, sliceFar, resolution);
        sliceNear = sliceFar;
    }
    return cascades;
}

} // namespace eng
