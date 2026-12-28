#include <engine/scene_edit/gizmo.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace eng {
namespace {

constexpr float kReach = 0.07f; // distância até a alça que ainda conta, em frações do tamanho
constexpr int kRingSteps = 48;

int axisOf(Handle handle) {
    switch (handle) {
    case Handle::Y:
    case Handle::PlaneY: return 1;
    case Handle::Z:
    case Handle::PlaneZ: return 2;
    default: return 0;
    }
}

bool isAxis(Handle handle) { return handle == Handle::X || handle == Handle::Y || handle == Handle::Z; }

float snapped(float value, float snap) { return snap > 0 ? std::round(value / snap) * snap : value; }

// Ponto da reta (point, axis) mais próximo do raio.
std::optional<Vec3> closestOnLine(const Ray& ray, Vec3 point, Vec3 axis) {
    const float mixed = dot(axis, ray.direction);
    const float divisor = 1 - mixed * mixed;
    if (divisor < 1e-3f) return std::nullopt; // olhando ao longo do eixo
    const Vec3 start = point - ray.origin;
    return point + axis * ((mixed * dot(start, ray.direction) - dot(start, axis)) / divisor);
}

} // namespace

bool gizmoHas(Tool tool, const GizmoPlace& place, int axis) { return !place.flat || (axis == 2) == (tool == Tool::Rotate); }

Vec3 gizmoAxis(const GizmoPlace& place, int axis) {
    return rotate(place.axes, {axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f});
}

std::array<Vec3, 4> gizmoPlane(const GizmoPlace& place, int axis) {
    const Vec3 u = gizmoAxis(place, (axis + 1) % 3) * place.size;
    const Vec3 v = gizmoAxis(place, (axis + 2) % 3) * place.size;
    return {place.center + u * kPlaneNear + v * kPlaneNear, place.center + u * kPlaneFar + v * kPlaneNear,
            place.center + u * kPlaneFar + v * kPlaneFar, place.center + u * kPlaneNear + v * kPlaneFar};
}

Vec3 gizmoRing(const GizmoPlace& place, int axis, float angle) {
    return place.center + (gizmoAxis(place, (axis + 1) % 3) * std::cos(angle) +
                           gizmoAxis(place, (axis + 2) % 3) * std::sin(angle)) * place.size;
}

Handle pickHandle(Tool tool, const GizmoPlace& place, const Ray& ray) {
    constexpr std::array kAxes{Handle::X, Handle::Y, Handle::Z};
    constexpr std::array kPlanes{Handle::PlaneX, Handle::PlaneY, Handle::PlaneZ};
    if (tool != Tool::Rotate) {
        const Vec3 toCenter = place.center - ray.origin;
        const float along = std::max(dot(toCenter, ray.direction), 0.0f);
        if (length(toCenter - ray.direction * along) < 0.1f * place.size) return Handle::Center;
    }
    if (tool == Tool::Move) {
        for (int axis = 0; axis < 3; ++axis) {
            if (place.flat && axis != 2) continue;
            const auto hit = hitPlane(ray, place.center, gizmoAxis(place, axis));
            if (!hit) continue;
            const float u = dot(*hit - place.center, gizmoAxis(place, (axis + 1) % 3)) / place.size;
            const float v = dot(*hit - place.center, gizmoAxis(place, (axis + 2) % 3)) / place.size;
            if (std::min(u, v) >= kPlaneNear && std::max(u, v) <= kPlaneFar) return kPlanes[static_cast<size_t>(axis)];
        }
    }
    Handle best = Handle::None;
    float nearest = kReach * place.size;
    for (int axis = 0; axis < 3; ++axis) {
        if (!gizmoHas(tool, place, axis)) continue;
        float distance = std::numeric_limits<float>::max();
        if (tool == Tool::Rotate) {
            for (int i = 0; i < kRingSteps; ++i) {
                const float step = radians(360.0f / kRingSteps);
                distance = std::min(distance, distanceToSegment(ray, gizmoRing(place, axis, step * static_cast<float>(i)),
                                                                gizmoRing(place, axis, step * static_cast<float>(i + 1))));
            }
        } else {
            distance = distanceToSegment(ray, place.center, place.center + gizmoAxis(place, axis) * place.size);
        }
        if (distance < nearest) {
            nearest = distance;
            best = kAxes[static_cast<size_t>(axis)];
        }
    }
    return best;
}

GizmoDrag::GizmoDrag(Tool tool, Handle handle, const GizmoPlace& place, const Ray& ray, Vec3 forward)
    : tool_(tool), handle_(handle), place_(place), forward_(forward), start_(grab(ray).value_or(place.center)) {}

std::optional<Vec3> GizmoDrag::grab(const Ray& ray) const {
    const Vec3 axis = gizmoAxis(place_, axisOf(handle_));
    if (handle_ == Handle::Center) return hitPlane(ray, place_.center, forward_);
    if (tool_ == Tool::Rotate || !isAxis(handle_)) return hitPlane(ray, place_.center, axis);
    return closestOnLine(ray, place_.center, axis);
}

GizmoDelta GizmoDrag::update(const Ray& ray, float snap) {
    const std::optional<Vec3> point = grab(ray);
    if (!point || handle_ == Handle::None) return last_;
    const Vec3 moved = *point - start_;
    const int axis = axisOf(handle_);
    GizmoDelta delta;
    switch (tool_) {
    case Tool::Move:
        for (int i = 0; i < 3; ++i) {
            const Vec3 direction = gizmoAxis(place_, i);
            if (isAxis(handle_) ? i == axis : handle_ == Handle::Center || i != axis)
                delta.move += direction * snapped(dot(moved, direction), snap);
        }
        break;
    case Tool::Rotate: {
        const Vec3 u = gizmoAxis(place_, (axis + 1) % 3);
        const Vec3 v = gizmoAxis(place_, (axis + 2) % 3);
        const auto angle = [&](Vec3 p) { return std::atan2(dot(p - place_.center, v), dot(p - place_.center, u)); };
        delta.turn = axisAngle(gizmoAxis(place_, axis), snapped(angle(*point) - angle(start_), radians(snap)));
        break;
    }
    case Tool::Scale: {
        const auto factor = [&](float distance) { return std::max(snapped(1 + distance / place_.size, snap), 0.01f); };
        if (handle_ == Handle::Center) { // para cima e para a direita aumenta
            const Vec3 side = cross(forward_, {0, 1, 0});
            const Vec3 right = length(side) > 1e-3f ? normalize(side) : Vec3{1, 0, 0};
            const float all = factor(dot(moved, right + cross(right, forward_)));
            delta.scale = {all, all, all};
        } else {
            (axis == 0 ? delta.scale.x : axis == 1 ? delta.scale.y : delta.scale.z) =
                factor(dot(moved, gizmoAxis(place_, axis)));
        }
        break;
    }
    }
    return last_ = delta;
}

Transform GizmoDrag::apply(const Transform& start, const GizmoDelta& delta) const {
    return {place_.center + rotate(delta.turn, start.position - place_.center) + delta.move,
            normalize(delta.turn * start.rotation), start.scale * delta.scale};
}

} // namespace eng
