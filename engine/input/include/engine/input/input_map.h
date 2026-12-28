#pragma once
#include <engine/core/json.h>
#include <engine/platform/input.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Liga teclas e botões às ações do jogo, conforme um arquivo:
//   {"actions": {"jump": ["Space", "PadSouth"]},
//    "sticks": {"move": {"up": ["W"], "down": ["S"], "left": ["A"], "right": ["D"], "pad": "left"}}}
// Botões de controle levam "Pad" na frente do nome; os gatilhos são "PadLeftTrigger" e
// "PadRightTrigger". Todos os controles conectados valem.
class InputMap {
public:
    // Lança std::runtime_error indicando o nome com problema.
    explicit InputMap(const Json& json);

    void update(const Input& input); // uma vez por quadro

    bool has(std::string_view action) const { return actions_.contains(action); }
    bool hasStick(std::string_view name) const { return sticks_.contains(name); }
    // Lançam std::runtime_error se o nome não estiver no arquivo.
    bool down(std::string_view action) const;
    bool pressed(std::string_view action) const; // apertado neste quadro
    Stick stick(std::string_view name) const;    // comprimento até 1
    // Ações apertadas, uma por bit, na ordem do arquivo; no máximo 32 ações.
    uint32_t downMask() const;
    bool uses(Key key) const; // alguma ação a tem

private:
    enum class Side { None, Left, Right };
    using Source = std::function<bool(const Input&)>;
    struct Action {
        std::vector<Source> sources;
        uint32_t bit = 0;
        bool down = false;
        bool pressed = false;
    };
    struct StickBinding {
        std::vector<Source> up, down, left, right;
        Side pad = Side::None;
        bool triggers = false; // para cima e para baixo vêm dos gatilhos, e os dois eixos não se limitam
        Stick value;
    };

    static std::vector<Source> sources(const Json& names);
    const Action& action(std::string_view name) const;

    std::map<std::string, Action, std::less<>> actions_;
    std::map<std::string, StickBinding, std::less<>> sticks_;
};

} // namespace eng
