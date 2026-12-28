#pragma once
#include <engine/platform/input.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include <vector>

namespace eng {

// Abre e fecha os controles conforme são conectados. Exige SDL_INIT_GAMEPAD.
class Gamepads {
public:
    Gamepads() = default;
    ~Gamepads();
    Gamepads(const Gamepads&) = delete;
    Gamepads& operator=(const Gamepads&) = delete;

    void handle(const SDL_Event& event);
    void read(std::vector<Gamepad>& state) const; // chame depois de processar os eventos

    // Falso se o controle saiu ou não tem o recurso.
    bool rumble(uint32_t id, float low, float high, float seconds) const;
    bool setLight(uint32_t id, uint8_t r, uint8_t g, uint8_t b) const;

private:
    std::vector<SDL_Gamepad*> open_;
};

} // namespace eng
