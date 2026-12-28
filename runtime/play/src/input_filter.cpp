#include "input_filter.h"

#include <algorithm>

namespace eng {

Input InputFilter::apply(const Input& input, Use use) {
    Input result = input;
    for (size_t i = 0; i < input.keys.size(); ++i) {
        const auto key = static_cast<Key>(i);
        const bool isMouse = key == Key::MouseLeft || key == Key::MouseRight || key == Key::MouseMiddle;
        const bool taken = use.screens || (isMouse ? use.mouse : use.keyboard);
        ignoredKeys_[i] = input.keys[i] && (taken || ignoredKeys_[i]);
        result.keys[i] = input.keys[i] && !ignoredKeys_[i];
    }
    for (size_t i = 0; i < ignoredButtons_.size(); ++i) {
        const auto button = static_cast<GamepadButton>(i);
        const bool down = std::ranges::any_of(input.gamepads, [&](const Gamepad& pad) { return pad.down(button); });
        ignoredButtons_[i] = down && (use.screens || ignoredButtons_[i]);
        if (ignoredButtons_[i])
            for (Gamepad& pad : result.gamepads) pad.buttons[i] = false;
    }
    if (use.screens || use.mouse) result.wheel = 0;
    if (use.screens) {
        result.mouseX = result.mouseY = 0;
        for (Gamepad& pad : result.gamepads) {
            pad.left = pad.right = {};
            pad.leftTrigger = pad.rightTrigger = 0;
        }
    }
    return result;
}

} // namespace eng
