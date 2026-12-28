#include <engine/platform/input.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>

namespace eng {
namespace {

// Na ordem das enumerações.
constexpr std::string_view kKeyNames[] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S",
    "T", "U", "V", "W", "X", "Y", "Z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "F1", "F2",
    "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "Up", "Down", "Left", "Right",
    "Space", "Enter", "Escape", "Tab", "Backspace", "Shift", "Control", "Alt", "MouseLeft", "MouseRight",
    "MouseMiddle"};
constexpr std::string_view kButtonNames[] = {
    "South", "East", "West", "North", "Back", "Guide", "Start", "LeftStick", "RightStick",
    "LeftShoulder", "RightShoulder", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "Touchpad"};
static_assert(std::size(kKeyNames) == static_cast<size_t>(Key::Count));
static_assert(std::size(kButtonNames) == static_cast<size_t>(GamepadButton::Count));

template <class T>
std::optional<T> fromName(std::span<const std::string_view> names, std::string_view name) {
    const auto found = std::ranges::find(names, name);
    if (found == names.end()) return std::nullopt;
    return static_cast<T>(found - names.begin());
}

} // namespace

std::optional<Key> keyFromName(std::string_view name) { return fromName<Key>(kKeyNames, name); }
std::optional<GamepadButton> gamepadButtonFromName(std::string_view name) {
    return fromName<GamepadButton>(kButtonNames, name);
}

Stick applyDeadzone(Stick raw, float deadzone) {
    const float amount = std::hypot(raw.x, raw.y);
    if (amount <= deadzone) return {};
    const float scale = std::min((amount - deadzone) / (1 - deadzone), 1.0f) / amount;
    return {raw.x * scale, raw.y * scale};
}

} // namespace eng
