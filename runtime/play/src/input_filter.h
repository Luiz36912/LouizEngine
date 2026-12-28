#pragma once
#include <engine/platform/input.h>

#include <array>
#include <cstddef>

namespace eng {

// Separa o que é do jogo do que é das telas. Uma tecla apertada em um menu só volta a valer
// para o jogo depois de solta: o Enter que fecha o menu não faz o personagem agir.
class InputFilter {
public:
    struct Use {
        bool screens = false;  // tudo é das telas
        bool keyboard = false; // o teclado escreve em um campo
        bool mouse = false;    // o mouse está sobre um botão
    };
    Input apply(const Input& input, Use use);

private:
    std::array<bool, static_cast<size_t>(Key::Count)> ignoredKeys_{};
    std::array<bool, static_cast<size_t>(GamepadButton::Count)> ignoredButtons_{};
};

} // namespace eng
