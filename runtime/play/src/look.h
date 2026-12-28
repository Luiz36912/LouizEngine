#pragma once
#include <engine/input/input_map.h>
#include <engine/platform/window.h>

namespace eng {

// O gosto da pessoa: ver Preferences.
struct LookTaste {
    float mouse = 1; // velocidade
    bool inverted = false; // para cima vira para baixo
};

// Giro da câmera: ação "turnCamera" com o mouse, ou o direcional "look". A ação pode faltar no
// jogo; captured = o mouse sempre gira.
struct Look {
    float yaw = 0; // radianos, como em Camera
    float pitch = 0;

    void update(Window& window, const Input& input, const InputMap& actions, float seconds, float minPitch, float maxPitch,
                bool captured = false, const LookTaste& taste = {});
};

} // namespace eng
