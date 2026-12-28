#pragma once
#include <engine/physics/body.h>
#include <engine/physics/joint.h>
#include <engine/physics/vehicle.h>
#include <engine/renderer/camera.h>
#include <engine/scene/components.h>
#include <engine/scene_edit/gizmo.h>

#include <imgui.h>

#include <optional>

namespace eng {

// Relação entre um ponto do mundo e um pixel do painel da cena.
struct Projection {
    Projection(const Camera& camera, ImVec2 corner, ImVec2 size);

    std::optional<ImVec2> toScreen(Vec3 point) const; // vazio se estiver atrás da câmera
    Ray toRay(ImVec2 pixel) const;
    float unitsPerPixel(Vec3 point) const; // tamanho de um pixel à distância do ponto

    Camera camera;
    ImVec2 corner;
    ImVec2 size;
    Mat4 viewProjection;
};

// Linhas por cima da cena, desenhadas com o ImGui.
void drawLine(ImDrawList& list, const Projection& view, Vec3 a, Vec3 b, ImU32 color, float thickness = 1.5f);
void drawBox(ImDrawList& list, const Projection& view, const Transform& place, Vec3 low, Vec3 high, ImU32 color);
void drawBody(ImDrawList& list, const Projection& view, const Transform& place, const Body& body, ImU32 color);
// De onde saem e para onde vão, na metade da vida.
void drawParticles(ImDrawList& list, const Projection& view, const Transform& place, const Particles& particles, ImU32 color);
void drawLight(ImDrawList& list, const Projection& view, const Transform& place, const Light& light, ImU32 color);
// O ponto e o eixo; other: lugar do outro objeto, para a corda.
void drawJoint(ImDrawList& list, const Projection& view, const Transform& place, const Joint& joint, const Transform& other, ImU32 color);
void drawWheel(ImDrawList& list, const Projection& view, const Transform& place, const Wheel& wheel, ImU32 color);
void drawSeat(ImDrawList& list, const Projection& view, const Transform& place, const Seat& seat, ImU32 color); // e a saída
void drawGizmo(ImDrawList& list, const Projection& view, Tool tool, const GizmoPlace& place, Handle active);

} // namespace eng
