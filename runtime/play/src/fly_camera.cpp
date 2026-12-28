#include "fly_camera.h"

#include <algorithm>
#include <cmath>

namespace eng {

void FlyCamera::update(Window& window, const Input& input, const InputMap& actions, float seconds) {
    look_.update(window, input, actions, seconds, radians(-89), radians(89));
    camera_.yaw = look_.yaw;
    camera_.pitch = look_.pitch;
    speed_ = std::clamp(speed_ * std::pow(1.2f, input.wheel), 1.0f, 500.0f);

    const auto down = [&](const char* name) { return actions.has(name) && actions.down(name); }; // o jogo pode não ter
    const float rise = static_cast<float>(down("up")) - static_cast<float>(down("down"));
    const Stick move = actions.hasStick("move") ? actions.stick("move") : Stick{};
    Vec3 direction = camera_.forward() * move.y + camera_.right() * move.x + Vec3{0, rise, 0};
    if (const float amount = length(direction); amount > 1) direction = direction * (1 / amount);
    camera_.position += direction * (speed_ * (down("fast") ? 4.0f : 1.0f) * seconds);
}

} // namespace eng
