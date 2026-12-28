#pragma once
#include <engine/scene_edit/ray.h>

#include <array>

namespace eng {

enum class Tool { Move, Rotate, Scale };

// As alças que se arrasta com o mouse. PlaneX move no plano perpendicular a X. Center
// move no plano da tela, ou muda a escala por igual.
enum class Handle { None, X, Y, Z, PlaneX, PlaneY, PlaneZ, Center };

struct GizmoPlace {
    Vec3 center;
    Quat axes;
    float size = 1; // comprimento das alças no mundo
    bool flat = false; // visto de frente, em 2D: só as alças que mexem no plano XY
};

// Quadrado das alças Plane*, em frações de GizmoPlace::size.
inline constexpr float kPlaneNear = 0.25f;
inline constexpr float kPlaneFar = 0.5f;

bool gizmoHas(Tool tool, const GizmoPlace& place, int axis);               // se a alça deste eixo existe
Vec3 gizmoAxis(const GizmoPlace& place, int axis);                         // 0 = X, 1 = Y, 2 = Z
std::array<Vec3, 4> gizmoPlane(const GizmoPlace& place, int axis);         // cantos do quadrado
Vec3 gizmoRing(const GizmoPlace& place, int axis, float angle);            // ponto do anel de rotação
Handle pickHandle(Tool tool, const GizmoPlace& place, const Ray& ray);     // a alça sob o mouse

// O quanto a alça já foi arrastada.
struct GizmoDelta {
    Vec3 move;
    Quat turn;
    Vec3 scale{1, 1, 1};
};

// Um arrasto, do apertar ao soltar.
class GizmoDrag {
public:
    // forward = direção da câmera.
    GizmoDrag(Tool tool, Handle handle, const GizmoPlace& place, const Ray& ray, Vec3 forward);

    // Com snap, anda de snap em snap: unidades, graus ou fração da escala.
    GizmoDelta update(const Ray& ray, float snap = 0);

    // Onde fica um objeto que estava em start (posição no mundo) quando o arrasto começou.
    Transform apply(const Transform& start, const GizmoDelta& delta) const;

private:
    std::optional<Vec3> grab(const Ray& ray) const; // ponto da alça sob o raio

    Tool tool_;
    Handle handle_;
    GizmoPlace place_;
    Vec3 forward_;
    Vec3 start_;
    GizmoDelta last_; // mantido quando o raio não encontra a alça
};

} // namespace eng
