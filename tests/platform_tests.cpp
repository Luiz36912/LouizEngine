#include "check.h"

#include "gamepads.h"

#include <engine/platform/filesystem.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace eng;

namespace {

void deadzone() {
    CHECK(applyDeadzone({0.1f, 0.05f}).x == 0);
    CHECK(applyDeadzone({0.151f, 0}).x < 0.01f); // sem salto na borda
    CHECK(std::abs(applyDeadzone({0, -1}).y + 1) < 1e-5f);
    const Stick diagonal = applyDeadzone({1, 1}); // alguns controles passam de 1
    CHECK(std::abs(std::hypot(diagonal.x, diagonal.y) - 1) < 1e-5f);
}

struct Feedback {
    uint16_t low = 0, high = 0;
    uint8_t r = 0, g = 0, b = 0;
};

void pump(Gamepads& gamepads, std::vector<Gamepad>& state) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) gamepads.handle(event);
    gamepads.read(state);
}

// Controle virtual da SDL com a identificação USB do modelo real.
void virtualGamepad(uint16_t vendor, uint16_t product, GamepadType expected) {
    Gamepads gamepads;
    std::vector<Gamepad> state;
    pump(gamepads, state);
    const size_t before = state.size(); // pode haver controles reais conectados

    Feedback feedback;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Controle de teste";
    desc.userdata = &feedback;
    desc.Rumble = [](void* user, Uint16 low, Uint16 high) {
        static_cast<Feedback*>(user)->low = low;
        static_cast<Feedback*>(user)->high = high;
        return true;
    };
    desc.SetLED = [](void* user, Uint8 r, Uint8 g, Uint8 b) {
        auto* out = static_cast<Feedback*>(user);
        out->r = r;
        out->g = g;
        out->b = b;
        return true;
    };
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    pump(gamepads, state);
    CHECK(state.size() == before + 1);
    if (state.size() != before + 1) return;
    CHECK(state.back().id == id);
    CHECK(state.back().type == expected);

    SDL_Joystick* device = SDL_GetJoystickFromID(id);
    SDL_SetJoystickVirtualButton(device, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_SetJoystickVirtualAxis(device, SDL_GAMEPAD_AXIS_LEFTY, -32768); // para cima
    SDL_SetJoystickVirtualAxis(device, SDL_GAMEPAD_AXIS_RIGHTX, 32767);
    SDL_SetJoystickVirtualAxis(device, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768); // solto
    SDL_SetJoystickVirtualAxis(device, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    pump(gamepads, state);
    const Gamepad& gamepad = state.back();
    CHECK(gamepad.down(GamepadButton::South));
    CHECK(!gamepad.down(GamepadButton::East));
    CHECK(gamepad.left.y > 0.99f && gamepad.left.x == 0);
    CHECK(gamepad.right.x > 0.99f);
    CHECK(gamepad.leftTrigger < 0.01f && gamepad.rightTrigger > 0.99f);

    CHECK(gamepads.rumble(id, 1, 0.5f, 0.2f));
    CHECK(feedback.low == 65535 && feedback.high == 32767);
    CHECK(gamepads.setLight(id, 10, 20, 30));
    CHECK(feedback.r == 10 && feedback.g == 20 && feedback.b == 30);

    SDL_DetachVirtualJoystick(id);
    pump(gamepads, state);
    CHECK(state.size() == before);
    CHECK(!gamepads.rumble(id, 1, 1, 0.1f)); // já desconectado
}

} // namespace

int main() {
    deadzone();
    CHECK(std::filesystem::is_directory(executableDir()));

    SDL_SetMainReady();
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    virtualGamepad(0x054C, 0x0CE6, GamepadType::PlayStation5); // DualSense
    virtualGamepad(0x054C, 0x09CC, GamepadType::PlayStation4); // DualShock 4
    virtualGamepad(0x045E, 0x0B12, GamepadType::Xbox);         // Xbox Series X|S
    SDL_Quit();
    return testResult();
}
