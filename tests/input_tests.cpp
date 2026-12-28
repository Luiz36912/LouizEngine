#include "check.h"

#include <engine/input/input_map.h>

#include <cmath>

using namespace eng;

namespace {

const char* const kMap = R"({
  "actions": {"jump": ["Space", "PadSouth"], "fire": ["MouseLeft", "PadRightTrigger"]},
  "sticks": {"move": {"up": ["W", "Up"], "down": ["S"], "left": ["A"], "right": ["D"], "pad": "left"}}
})";

void press(Input& input, Key key, bool down = true) { input.keys[static_cast<size_t>(key)] = down; }

void actions() {
    InputMap map(Json::parse(kMap));
    Input input;
    map.update(input);
    CHECK(!map.down("jump") && !map.pressed("jump"));
    press(input, Key::Space);
    map.update(input);
    CHECK(map.down("jump") && map.pressed("jump"));
    map.update(input);
    CHECK(map.down("jump") && !map.pressed("jump")); // só no primeiro quadro

    input.gamepads.resize(2); // qualquer controle vale, e não repete o que já está apertado
    input.gamepads[1].buttons[static_cast<size_t>(GamepadButton::South)] = true;
    press(input, Key::Space, false);
    map.update(input);
    CHECK(map.down("jump") && !map.pressed("jump"));
    input.gamepads[0].rightTrigger = 0.8f;
    map.update(input);
    CHECK(map.pressed("fire"));
    CHECK(map.downMask() == 3); // jump e fire, na ordem do arquivo
}

void sticks() {
    InputMap map(Json::parse(kMap));
    Input input;
    press(input, Key::W);
    press(input, Key::D);
    map.update(input);
    const Stick diagonal = map.stick("move");
    CHECK(std::abs(std::hypot(diagonal.x, diagonal.y) - 1) < 1e-5f && diagonal.x > 0.7f && diagonal.y > 0.7f);
    press(input, Key::D, false);
    press(input, Key::S);
    map.update(input);
    CHECK(map.stick("move").y == 0); // opostos se anulam
    input = {};
    input.gamepads.resize(1);
    input.gamepads[0].left = {0.5f, -0.25f};
    map.update(input);
    CHECK(map.stick("move").x == 0.5f && map.stick("move").y == -0.25f);
}

void errors() {
    CHECK(throws<std::runtime_error>([] { InputMap(Json::parse(R"({"actions": {"a": ["Espaço"]}, "sticks": {}})")); }));
    CHECK(throws<std::runtime_error>([] { InputMap(Json::parse(R"({"actions": {"a": ["PadX"]}, "sticks": {}})")); }));
    CHECK(throws<std::runtime_error>([] { InputMap(Json::parse(R"({"actions": {}, "sticks": {"m": {"cima": []}}})")); }));
    const InputMap map(Json::parse(kMap));
    CHECK(throws<std::runtime_error>([&] { map.down("pular"); }));
    CHECK(throws<std::runtime_error>([&] { map.stick("jump"); }));
    CHECK(keyFromName("Z") == Key::Z && keyFromName("9") == Key::Digit9 && keyFromName("F12") == Key::F12);
    CHECK(keyFromName("MouseMiddle") == Key::MouseMiddle && !keyFromName(""));
    CHECK(gamepadButtonFromName("Touchpad") == GamepadButton::Touchpad);
}

} // namespace

int main() {
    actions();
    sticks();
    errors();
    return testResult();
}
