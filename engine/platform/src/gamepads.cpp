#include "gamepads.h"

#include <engine/core/log.h>

#include <algorithm>

namespace eng {
namespace {

constexpr std::array<SDL_GamepadButton, static_cast<size_t>(GamepadButton::Count)> kButtons{
    SDL_GAMEPAD_BUTTON_SOUTH,         SDL_GAMEPAD_BUTTON_EAST,       SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,         SDL_GAMEPAD_BUTTON_BACK,       SDL_GAMEPAD_BUTTON_GUIDE,
    SDL_GAMEPAD_BUTTON_START,         SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_DPAD_UP,       SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
    SDL_GAMEPAD_BUTTON_DPAD_RIGHT,    SDL_GAMEPAD_BUTTON_TOUCHPAD,
};

GamepadType toType(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: // inclui Series X|S
        return GamepadType::Xbox;
    case SDL_GAMEPAD_TYPE_PS4: return GamepadType::PlayStation4;
    case SDL_GAMEPAD_TYPE_PS5: return GamepadType::PlayStation5;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return GamepadType::Nintendo;
    default: return GamepadType::Generic;
    }
}

float axis(SDL_Gamepad* gamepad, SDL_GamepadAxis which) {
    return std::max(static_cast<float>(SDL_GetGamepadAxis(gamepad, which)) / 32767.0f, -1.0f);
}

std::string nameOf(SDL_Gamepad* gamepad) {
    const char* name = SDL_GetGamepadName(gamepad);
    return name ? name : "desconhecido";
}

uint16_t toMotor(float amount) { return static_cast<uint16_t>(std::clamp(amount, 0.0f, 1.0f) * 65535.0f); }

} // namespace

Gamepads::~Gamepads() {
    for (SDL_Gamepad* gamepad : open_) SDL_CloseGamepad(gamepad);
}

void Gamepads::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        if (std::ranges::find(open_, event.gdevice.which, SDL_GetGamepadID) != open_.end()) return;
        SDL_Gamepad* gamepad = SDL_OpenGamepad(event.gdevice.which);
        if (!gamepad) {
            log::warn("Controle não pôde ser aberto: {}", SDL_GetError());
            return;
        }
        open_.push_back(gamepad);
        log::info("Controle conectado: {}", nameOf(gamepad));
    } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        const auto found = std::ranges::find(open_, event.gdevice.which, SDL_GetGamepadID);
        if (found == open_.end()) return;
        log::info("Controle desconectado: {}", nameOf(*found));
        SDL_CloseGamepad(*found);
        open_.erase(found);
    }
}

void Gamepads::read(std::vector<Gamepad>& state) const {
    state.resize(open_.size());
    for (size_t i = 0; i < open_.size(); ++i) {
        SDL_Gamepad* source = open_[i];
        Gamepad& target = state[i];
        if (const uint32_t id = SDL_GetGamepadID(source); target.id != id) {
            target.id = id;
            target.type = toType(SDL_GetGamepadType(source));
            target.name = nameOf(source);
        }
        for (size_t button = 0; button < kButtons.size(); ++button)
            target.buttons[button] = SDL_GetGamepadButton(source, kButtons[button]);
        // Na SDL o Y dos analógicos cresce para baixo.
        target.left = applyDeadzone({axis(source, SDL_GAMEPAD_AXIS_LEFTX), -axis(source, SDL_GAMEPAD_AXIS_LEFTY)});
        target.right = applyDeadzone({axis(source, SDL_GAMEPAD_AXIS_RIGHTX), -axis(source, SDL_GAMEPAD_AXIS_RIGHTY)});
        target.leftTrigger = axis(source, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        target.rightTrigger = axis(source, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    }
}

bool Gamepads::rumble(uint32_t id, float low, float high, float seconds) const {
    const auto milliseconds = static_cast<uint32_t>(std::max(seconds, 0.0f) * 1000.0f);
    return SDL_RumbleGamepad(SDL_GetGamepadFromID(id), toMotor(low), toMotor(high), milliseconds);
}

bool Gamepads::setLight(uint32_t id, uint8_t r, uint8_t g, uint8_t b) const {
    return SDL_SetGamepadLED(SDL_GetGamepadFromID(id), r, g, b);
}

} // namespace eng
