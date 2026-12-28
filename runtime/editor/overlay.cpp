#include "overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace eng {
namespace {

constexpr std::array<ImU32, 3> kAxisColors{IM_COL32(235, 80, 80, 255), IM_COL32(110, 210, 80, 255),
                                           IM_COL32(85, 140, 255, 255)};
constexpr ImU32 kActiveColor = IM_COL32(255, 215, 60, 255);

Vec3 corner(Vec3 low, Vec3 high, int index) {
    return {index & 1 ? high.x : low.x, index & 2 ? high.y : low.y, index & 4 ? high.z : low.z};
}

} // namespace

Projection::Projection(const Camera& source, ImVec2 cornerAt, ImVec2 sizeOf) : camera(source), corner(cornerAt), size(sizeOf) {
    viewProjection = camera.projection(size.x / size.y) * camera.view();
}

std::optional<ImVec2> Projection::toScreen(Vec3 point) const {
    const Vec4 clip = viewProjection * toVec4(point, 1);
    if (clip.w < camera.nearPlane) return std::nullopt;
    return ImVec2(corner.x + (clip.x / clip.w + 1) * 0.5f * size.x, corner.y + (1 - clip.y / clip.w) * 0.5f * size.y);
}

Ray Projection::toRay(ImVec2 pixel) const {
    Ray ray{camera.position, camera.ray((pixel.x - corner.x) / size.x * 2 - 1, 1 - (pixel.y - corner.y) / size.y * 2, size.x / size.y)};
    constexpr float kFront = 400; // uma câmera reta está longe demais de tudo para as contas saírem exatas
    if (camera.isFlat()) ray.origin += ray.direction * (camera.focus - kFront);
    return ray;
}

float Projection::unitsPerPixel(Vec3 point) const {
    const float depth = std::max(dot(point - camera.position, camera.forward()), camera.nearPlane);
    return depth * std::tan(camera.fovY * 0.5f) * 2 / size.y;
}

void drawLine(ImDrawList& list, const Projection& view, Vec3 a, Vec3 b, ImU32 color, float thickness) {
    // Corta o que passa por trás da câmera.
    const Vec3 forward = view.camera.forward();
    const float limit = view.camera.nearPlane * 1.01f;
    const float da = dot(a - view.camera.position, forward) - limit;
    const float db = dot(b - view.camera.position, forward) - limit;
    if (da < 0 && db < 0) return;
    if (da < 0) a = blend(a, b, da / (da - db));
    if (db < 0) b = blend(b, a, db / (db - da));
    const auto from = view.toScreen(a);
    const auto to = view.toScreen(b);
    if (from && to) list.AddLine(*from, *to, color, thickness);
}

void drawBox(ImDrawList& list, const Projection& view, const Transform& place, Vec3 low, Vec3 high, ImU32 color) {
    const auto at = [&](int index) { return place.position + rotate(place.rotation, corner(low, high, index) * place.scale); };
    for (int from = 0; from < 8; ++from)
        for (const int axis : {1, 2, 4})
            if (!(from & axis)) drawLine(list, view, at(from), at(from | axis), color);
}

void drawBody(ImDrawList& list, const Projection& view, const Transform& place, const Body& body, ImU32 color) {
    const Transform center{place.position + rotate(place.rotation, body.offset * place.scale), place.rotation, {1, 1, 1}};
    const Vec3 size = body.size * place.scale;
    const Vec3 half = size * 0.5f;
    for (const char* shape : {"model", "terrain", "plants", "tiles"})
        if (body.shape == StringId(shape)) return; // coincide com o que já aparece
    if (body.shape == StringId("box")) return drawBox(list, view, center, -half, half, color);

    constexpr int kSteps = 32;
    const float radius = std::abs(half.x);
    const auto arc = [&](Vec3 middle, Vec3 u, Vec3 v, float turns) {
        Vec3 previous = center.position + rotate(center.rotation, middle + u * radius);
        for (int i = 1; i <= kSteps; ++i) {
            const float angle = turns * 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSteps;
            const Vec3 next = center.position +
                              rotate(center.rotation, middle + (u * std::cos(angle) + v * std::sin(angle)) * radius);
            drawLine(list, view, previous, next, color);
            previous = next;
        }
    };
    const Vec3 x{1, 0, 0};
    const Vec3 y{0, 1, 0};
    const Vec3 z{0, 0, 1};
    if (body.shape == StringId("sphere")) {
        arc({}, x, y, 1);
        arc({}, y, z, 1);
        arc({}, z, x, 1);
        return;
    }
    // Cilindro ou cápsula: dois anéis ligados por quatro linhas.
    const bool capsule = body.shape == StringId("capsule");
    const float rise = capsule ? std::max(std::abs(half.y) - radius, 0.0f) : std::abs(half.y);
    for (const float end : {-rise, rise}) {
        arc(y * end, x, z, 1);
        if (!capsule) continue;
        const Vec3 out = y * (end < 0 ? -1.0f : 1.0f);
        arc(y * end, x, out, 0.5f);
        arc(y * end, z, out, 0.5f);
    }
    for (const Vec3 side : {x, -x, z, -z}) {
        const auto at = [&](float end) { return center.position + rotate(center.rotation, side * radius + y * end); };
        drawLine(list, view, at(-rise), at(rise), color);
    }
}

void drawParticles(ImDrawList& list, const Projection& view, const Transform& place, const Particles& particles, ImU32 color) {
    const Vec3 half = particles.area * 0.5f;
    if (length(half) > 0) drawBox(list, view, place, -half, half, color);
    drawLine(list, view, place.position, place.position + rotate(place.rotation, {0, particles.speed * particles.life * 0.5f, 0}), color);
}

namespace {

// Em relação a place, sem a escala.
void drawRing(ImDrawList& list, const Projection& view, const Transform& place, Vec3 center, Vec3 u, Vec3 v, float radius, ImU32 color) {
    constexpr int kSteps = 48;
    const auto at = [&](int step) {
        const float angle = 2 * std::numbers::pi_v<float> * static_cast<float>(step) / kSteps;
        return place.position + rotate(place.rotation, center + (u * std::cos(angle) + v * std::sin(angle)) * radius);
    };
    for (int i = 0; i < kSteps; ++i) drawLine(list, view, at(i), at(i + 1), color);
}

} // namespace

void drawJoint(ImDrawList& list, const Projection& view, const Transform& place, const Joint& joint, const Transform& other, ImU32 color) {
    const Vec3 point = place.position + rotate(place.rotation, joint.anchor * place.scale);
    if (joint.type == StringId("rope"))
        drawLine(list, view, point, other.position + rotate(other.rotation, joint.otherAnchor * other.scale), color);
    else if (const float size = length(joint.axis); size > 0 && joint.type != StringId("ball") && joint.type != StringId("fixed"))
        for (const float side : {-1.0f, 1.0f}) drawLine(list, view, point, point + rotate(place.rotation, joint.axis * (side / size)), color);
    const Transform center{point, place.rotation, {1, 1, 1}};
    drawRing(list, view, center, {}, {1, 0, 0}, {0, 0, 1}, 0.12f, color);
    drawRing(list, view, center, {}, {1, 0, 0}, {0, 1, 0}, 0.12f, color);
}

void drawWheel(ImDrawList& list, const Projection& view, const Transform& place, const Wheel& wheel, ImU32 color) {
    const Transform upright{place.position, place.rotation, {1, 1, 1}};
    for (const float side : {-0.5f, 0.5f}) drawRing(list, view, upright, {side * wheel.width, 0, 0}, {0, 1, 0}, {0, 0, 1}, wheel.radius, color);
}

void drawSeat(ImDrawList& list, const Projection& view, const Transform& place, const Seat& seat, ImU32 color) {
    const Vec3 exit = place.position + rotate(place.rotation, seat.exit);
    drawLine(list, view, place.position, exit, color);
    drawRing(list, view, {exit, place.rotation, {1, 1, 1}}, {}, {1, 0, 0}, {0, 0, 1}, 0.35f, color);
}

void drawLight(ImDrawList& list, const Projection& view, const Transform& place, const Light& light, ImU32 color) {
    const auto ring = [&](Vec3 center, Vec3 u, Vec3 v, float radius) { drawRing(list, view, place, center, u, v, radius, color); };
    const Vec3 x{1, 0, 0};
    const Vec3 y{0, 1, 0};
    const Vec3 z{0, 0, 1};
    if (light.angle <= 0 || light.angle >= 360) {
        ring({}, x, y, light.range);
        ring({}, y, z, light.range);
        ring({}, z, x, light.range);
        return;
    }
    const float half = radians(light.angle * 0.5f);
    const Vec3 middle = -z * (light.range * std::cos(half));
    const float radius = light.range * std::sin(half);
    ring(middle, x, y, radius);
    for (const Vec3 side : {x, -x, y, -y})
        drawLine(list, view, place.position, place.position + rotate(place.rotation, middle + side * radius), color);
}

namespace {

void drawArm(ImDrawList& list, const Projection& view, Tool tool, const GizmoPlace& place, int axis, ImU32 color) {
    const float unit = ImGui::GetFontSize() / 15;
    const Vec3 tip = place.center + gizmoAxis(place, axis) * place.size;
    drawLine(list, view, place.center, tip, color, 3 * unit);
    const auto end = view.toScreen(tip);
    const auto start = view.toScreen(place.center);
    if (end && start && tool == Tool::Move) { // ponta de seta
        const ImVec2 along(end->x - start->x, end->y - start->y);
        const float length = std::hypot(along.x, along.y);
        if (length > 1) {
            const ImVec2 u(along.x / length * 12 * unit, along.y / length * 12 * unit);
            const ImVec2 v(-u.y * 0.45f, u.x * 0.45f);
            list.AddTriangleFilled({end->x + u.x, end->y + u.y}, {end->x + v.x, end->y + v.y}, {end->x - v.x, end->y - v.y}, color);
        }
    } else if (end) {
        list.AddRectFilled({end->x - 5 * unit, end->y - 5 * unit}, {end->x + 5 * unit, end->y + 5 * unit}, color);
    }
}

} // namespace

void drawGizmo(ImDrawList& list, const Projection& view, Tool tool, const GizmoPlace& place, Handle active) {
    constexpr std::array kAxes{Handle::X, Handle::Y, Handle::Z};
    constexpr std::array kPlanes{Handle::PlaneX, Handle::PlaneY, Handle::PlaneZ};
    const float unit = ImGui::GetFontSize() / 15; // acompanha a escala da interface
    for (size_t i = 0; i < 3; ++i) {
        const int axis = static_cast<int>(i);
        const ImU32 color = active == kAxes[i] ? kActiveColor : kAxisColors[i];
        const bool shown = gizmoHas(tool, place, axis);
        if (!shown && tool == Tool::Rotate) continue;
        if (tool == Tool::Rotate) {
            constexpr int kSteps = 48;
            for (int step = 0; step < kSteps; ++step) {
                const auto at = [&](int index) { return gizmoRing(place, axis, radians(360.0f / kSteps) * static_cast<float>(index)); };
                drawLine(list, view, at(step), at(step + 1), color, 2.5f * unit);
            }
            continue;
        }
        if (shown) drawArm(list, view, tool, place, axis, color);
        if (tool == Tool::Move && (!place.flat || axis == 2)) {
            std::array<ImVec2, 4> square;
            bool visible = true;
            const auto corners = gizmoPlane(place, axis);
            for (size_t c = 0; c < 4; ++c) {
                const auto point = view.toScreen(corners[c]);
                visible = visible && point;
                if (point) square[c] = *point;
            }
            const ImU32 fill = active == kPlanes[i] ? kActiveColor : kAxisColors[i];
            if (visible) list.AddQuadFilled(square[0], square[1], square[2], square[3], (fill & 0x00FFFFFF) | 0x90000000);
        }
    }
    if (tool == Tool::Rotate) return;
    if (const auto center = view.toScreen(place.center))
        list.AddCircleFilled(*center, 6 * unit, active == Handle::Center ? kActiveColor : IM_COL32(230, 230, 230, 255));
}

} // namespace eng
