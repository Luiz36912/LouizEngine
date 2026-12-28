#pragma once
#include "look.h"

#include <engine/renderer/camera.h>
#include <session/game.h>

#include <optional>

namespace eng {

// A câmera do jogador, conforme o CameraRig dele.
class RigCamera {
public:
    // vehicle: em que a pessoa está, se houver: a câmera se alinha aos poucos com ele.
    void update(Window& window, const Input& input, const InputMap& actions, const CameraRig& rig, bool captured,
                float seconds, const World& world, Entity vehicle, const LookTaste& taste);
    // Depois de ClientSession::present(). A câmera se aproxima para não ficar atrás de paredes.
    // aspect: largura da imagem dividida pela altura.
    void place(const CameraRig& rig, World& world, Entity player, const PhysicsWorld& physics, Entity vehicle, float aspect);

    const Camera& camera() const { return camera_; }
    Vec3 listener() const { return listener_; } // de onde se ouve
    float heading() const { return heading_; }  // "para a frente" do personagem, em radianos

private:
    Entity target(const CameraRig& rig, World& world, Entity player);
    void placeFlat(const CameraRig& rig, float aspect);

    Look look_;
    float distance_ = 14; // pedida, já com a roda do mouse
    struct Shape { // o que a câmera em volta do alvo mostra agora: chega aos poucos ao pedido
        float distance = 14, side = 0, height = 0, fieldOfView = 60;
    };
    Shape shape_;
    bool followed_ = false; // no quadro anterior já estava em volta dele
    std::optional<CameraRig> applied_; // para notar o que os scripts mudaram
    Entity target_;
    Camera camera_;
    Vec3 focus_{0, 1, 20}; // antes de entrar na partida
    Vec3 listener_ = focus_;
    std::optional<Vec3> center_; // só em "flat": o que ela mostra no meio, que vai atrás de focus_
    float elapsed_ = 0;          // desde o quadro anterior
    float heading_ = 0;
    void alignWith(const World& world, Entity vehicle, const CameraRig& rig, float seconds);
    Entity vehicle_;            // em que estava no quadro anterior
    float vehicleYaw_ = 0;
    Vec3 vehiclePosition_;
    float sinceLook_ = 0;       // segundos desde que a pessoa girou a câmera
};

} // namespace eng
