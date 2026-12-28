#include "look.h"

#include <algorithm>
#include <cmath>

namespace eng {

void Look::update(Window& window, const Input& input, const InputMap& actions, float seconds, float minPitch, float maxPitch,
                  bool captured, const LookTaste& taste) {
    constexpr float kMouseSensitivity = 0.0025f; // radianos por ponto
    constexpr float kStickSpeed = 2.5f;          // radianos por segundo

    const bool looking = captured || (actions.has("turnCamera") && actions.down("turnCamera"));
    window.captureMouse(looking);
    const float up = taste.inverted ? -1.0f : 1.0f;
    if (looking && window.mouseCaptured()) {
        yaw -= input.mouseX * kMouseSensitivity * taste.mouse;
        pitch -= input.mouseY * kMouseSensitivity * taste.mouse * up;
    }
    const Stick stick = actions.hasStick("look") ? actions.stick("look") : Stick{}; // curva quadrática: mais precisão perto do centro
    yaw -= stick.x * std::abs(stick.x) * kStickSpeed * seconds;
    pitch += stick.y * std::abs(stick.y) * kStickSpeed * seconds * up;
    pitch = std::clamp(pitch, minPitch, maxPitch);
}

} // namespace eng
