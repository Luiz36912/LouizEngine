#include <engine/renderer/camera.h>

#include <algorithm>
#include <cmath>

namespace eng {

Camera Camera::flat(Vec3 center, float height, float yaw, float pitch) {
    constexpr float kFar = 5000;  // 1 unidade mais longe, 0,02% menor
    constexpr float kFront = 500; // o que está até esta distância à frente do plano ainda aparece
    Camera camera{.yaw = yaw, .pitch = pitch, .fovY = 2 * std::atan(std::max(height, 0.01f) * 0.5f / kFar), .nearPlane = kFar - kFront, .focus = kFar};
    camera.position = center - camera.forward() * kFar;
    return camera;
}

Vec3 Camera::forward() const {
    return {-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}
Vec3 Camera::right() const { return {std::cos(yaw), 0, -std::sin(yaw)}; }
Vec3 Camera::ray(float x, float y, float aspect) const {
    const float tangent = std::tan(fovY * 0.5f);
    const Vec3 side = right();
    return normalize(forward() + side * (x * tangent * aspect) + cross(side, forward()) * (y * tangent));
}
float Camera::distanceTo(Vec3 point) const {
    return isFlat() ? std::abs(dot(point - position, forward()) - focus) : length(point - position);
}
Mat4 Camera::view() const { return lookTo(position, forward(), cross(right(), forward())); } // vale também olhando reto para baixo
Mat4 Camera::projection(float aspect) const { return perspective(fovY, aspect, nearPlane); }

} // namespace eng
