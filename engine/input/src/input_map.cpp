#include <engine/input/input_map.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace eng {
namespace {

constexpr float kTriggerPoint = 0.5f;

std::function<bool(const Input&)> source(std::string_view name) {
    constexpr std::string_view kPad = "Pad";
    if (!name.starts_with(kPad)) {
        if (const auto key = keyFromName(name)) return [key = *key](const Input& input) { return input.down(key); };
    } else {
        const std::string_view button = name.substr(kPad.size());
        const auto anyPad = [](auto test) {
            return [test](const Input& input) { return std::ranges::any_of(input.gamepads, test); };
        };
        if (button == "LeftTrigger") return anyPad([](const Gamepad& pad) { return pad.leftTrigger > kTriggerPoint; });
        if (button == "RightTrigger")
            return anyPad([](const Gamepad& pad) { return pad.rightTrigger > kTriggerPoint; });
        if (const auto found = gamepadButtonFromName(button))
            return anyPad([found = *found](const Gamepad& pad) { return pad.down(found); });
    }
    throw std::runtime_error(std::format("tecla ou botão desconhecido \"{}\"", name));
}

} // namespace

std::vector<InputMap::Source> InputMap::sources(const Json& names) {
    std::vector<Source> result;
    for (const Json& name : names.items()) result.push_back(source(name.string()));
    return result;
}

InputMap::InputMap(const Json& json) {
    const auto each = [&](const char* section, auto&& read) {
        const Json& group = json.at(section);
        for (const std::string& name : group.keys()) {
            try {
                read(name, group.at(name));
            } catch (const std::runtime_error& error) {
                throw std::runtime_error(std::format("{}.{}: {}", section, name, error.what()));
            }
        }
    };
    if (json.at("actions").keys().size() > 32) throw std::runtime_error("actions: no máximo 32 ações");
    uint32_t next = 0;
    each("actions", [&](const std::string& name, const Json& value) {
        actions_[name] = {.sources = sources(value), .bit = 1u << next++};
    });
    each("sticks", [&](const std::string& name, const Json& value) {
        StickBinding& stick = sticks_[name];
        for (const std::string& key : value.keys()) {
            const Json& part = value.at(key);
            if (key == "up") stick.up = sources(part);
            else if (key == "down") stick.down = sources(part);
            else if (key == "left") stick.left = sources(part);
            else if (key == "right") stick.right = sources(part);
            else if (key == "pad" && part.string() == "left") stick.pad = Side::Left;
            else if (key == "pad" && part.string() == "right") stick.pad = Side::Right;
            else if (key == "triggers") stick.triggers = part.boolean();
            else throw std::runtime_error(std::format("campo inválido \"{}\"", key));
        }
    });
}

void InputMap::update(const Input& input) {
    const auto active = [&](const std::vector<Source>& sources) {
        return std::ranges::any_of(sources, [&](const Source& test) { return test(input); });
    };
    for (auto& [name, action] : actions_) {
        const bool before = action.down;
        action.down = active(action.sources);
        action.pressed = action.down && !before;
    }
    for (auto& [name, stick] : sticks_) {
        const auto axis = [&](const std::vector<Source>& positive, const std::vector<Source>& negative) {
            return static_cast<float>(active(positive)) - static_cast<float>(active(negative));
        };
        Stick value{axis(stick.right, stick.left), axis(stick.up, stick.down)};
        if (stick.pad != Side::None) {
            for (const Gamepad& pad : input.gamepads) {
                const Stick& side = stick.pad == Side::Left ? pad.left : pad.right;
                value.x += side.x;
                value.y += stick.triggers ? pad.rightTrigger - pad.leftTrigger : side.y;
            }
        }
        if (stick.triggers) {
            value.x = std::clamp(value.x, -1.0f, 1.0f);
            value.y = std::clamp(value.y, -1.0f, 1.0f);
        } else if (const float amount = std::hypot(value.x, value.y); amount > 1) {
            value.x /= amount;
            value.y /= amount;
        }
        stick.value = value;
    }
}

const InputMap::Action& InputMap::action(std::string_view name) const {
    const auto found = actions_.find(name);
    if (found == actions_.end()) throw std::runtime_error(std::format("ação \"{}\" não configurada", name));
    return found->second;
}

bool InputMap::down(std::string_view name) const { return action(name).down; }
bool InputMap::pressed(std::string_view name) const { return action(name).pressed; }

bool InputMap::uses(Key key) const {
    Input only;
    only.keys[static_cast<size_t>(key)] = true;
    return std::ranges::any_of(actions_, [&](const auto& entry) {
        return std::ranges::any_of(entry.second.sources, [&](const Source& source) { return source(only); });
    });
}

uint32_t InputMap::downMask() const {
    uint32_t mask = 0;
    for (const auto& [name, action] : actions_)
        if (action.down) mask |= action.bit;
    return mask;
}

Stick InputMap::stick(std::string_view name) const {
    const auto found = sticks_.find(name);
    if (found == sticks_.end()) throw std::runtime_error(std::format("direcional \"{}\" não configurado", name));
    return found->second.value;
}

} // namespace eng
