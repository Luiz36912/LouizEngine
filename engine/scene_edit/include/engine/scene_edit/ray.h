#pragma once
#include <engine/scene/components.h>

#include <optional>

namespace eng {

struct Ray {
    Vec3 origin;
    Vec3 direction; // unitária
};

// Distância até a caixa de cantos low e high, posta no mundo por place. Zero se o raio
// começar dentro dela.
std::optional<float> hitBox(const Ray& ray, const Transform& place, Vec3 low, Vec3 high);

std::optional<Vec3> hitPlane(const Ray& ray, Vec3 point, Vec3 normal);

// Menor distância entre o raio e o segmento de a até b.
float distanceToSegment(const Ray& ray, Vec3 a, Vec3 b);

} // namespace eng
