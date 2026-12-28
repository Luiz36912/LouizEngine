#pragma once
#include <engine/renderer/camera.h>

#include <array>
#include <cstdint>

namespace eng {

inline constexpr uint32_t kCascadeCount = 4;
inline constexpr uint32_t kSunMaps = kCascadeCount + 1; // e a larga

// Um mapa de sombra cobrindo uma faixa de distância da câmera: perto há mais detalhe.
struct Cascade {
    Mat4 viewProjection;
    float farDepth = 0;  // limite da faixa, medido na direção do olhar
    float texelSize = 0; // em unidades do mundo
};

std::array<Cascade, kCascadeCount> computeCascades(const Camera& camera, float aspect, Vec3 toSun, float distance,
                                                   uint32_t resolution);

// Uma só para tudo em volta de um ponto, para o que não depende de onde a câmera olha.
Cascade wideCascade(Vec3 center, float radius, Vec3 toSun, uint32_t resolution);

} // namespace eng
