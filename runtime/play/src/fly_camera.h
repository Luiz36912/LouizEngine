#pragma once
#include "look.h"

#include <engine/renderer/camera.h>

namespace eng {

// Câmera livre: "move" e "look" como no personagem, "up" e "down" sobem e
// descem, "fast" acelera e a roda do mouse ajusta a velocidade.
class FlyCamera {
public:
    explicit FlyCamera(const Camera& start) : camera_(start), look_{start.yaw, start.pitch} {}

    void update(Window& window, const Input& input, const InputMap& actions, float seconds);
    const Camera& camera() const { return camera_; }

private:
    Camera camera_;
    Look look_;
    float speed_ = 15; // unidades por segundo
};

} // namespace eng
