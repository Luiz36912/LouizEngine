#include <engine/scene_edit/ray.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace eng {

std::optional<float> hitBox(const Ray& ray, const Transform& place, Vec3 low, Vec3 high) {
    // Leva o raio para dentro do espaço da caixa; a escala não muda o parâmetro da reta.
    const auto divisor = [](float scale) { return std::abs(scale) < 1e-6f ? 1e-6f : scale; };
    const Vec3 shrink{1 / divisor(place.scale.x), 1 / divisor(place.scale.y), 1 / divisor(place.scale.z)};
    const Quat back = inverse(place.rotation);
    const Vec3 origin = rotate(back, ray.origin - place.position) * shrink;
    const Vec3 direction = rotate(back, ray.direction) * shrink;

    float enter = 0;
    float leave = std::numeric_limits<float>::max();
    const auto clip = [&](float start, float step, float from, float to) {
        if (step == 0) return start >= from && start <= to;
        const float a = (from - start) / step;
        const float b = (to - start) / step;
        enter = std::max(enter, std::min(a, b));
        leave = std::min(leave, std::max(a, b));
        return enter <= leave;
    };
    if (!clip(origin.x, direction.x, low.x, high.x) || !clip(origin.y, direction.y, low.y, high.y) ||
        !clip(origin.z, direction.z, low.z, high.z))
        return std::nullopt;
    return enter;
}

std::optional<Vec3> hitPlane(const Ray& ray, Vec3 point, Vec3 normal) {
    const float approach = dot(ray.direction, normal);
    if (std::abs(approach) < 1e-4f) return std::nullopt;
    const float distance = dot(point - ray.origin, normal) / approach;
    if (distance < 0) return std::nullopt;
    return ray.origin + ray.direction * distance;
}

float distanceToSegment(const Ray& ray, Vec3 a, Vec3 b) {
    const Vec3 along = b - a;
    const Vec3 start = a - ray.origin;
    const float squared = dot(along, along);
    const float mixed = dot(along, ray.direction);
    const float divisor = squared - mixed * mixed; // zero se forem paralelos
    float t = divisor > 1e-9f ? (mixed * dot(start, ray.direction) - dot(start, along)) / divisor : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    const Vec3 point = start + along * t;
    const float distance = std::max(dot(point, ray.direction), 0.0f);
    return length(point - ray.direction * distance);
}

} // namespace eng
