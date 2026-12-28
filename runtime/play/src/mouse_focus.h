#pragma once
#include <engine/platform/input.h>

namespace eng {

// Quando o mouse é do jogo e quando está livre. Esc solta; Esc de novo, um clique na cena ou fechar um menu prende. Se o jogo usa o
// Esc para algo, como fechar um mapa, só uma tela modal solta.
class MouseFocus {
public:
    struct Now {
        bool wanted = false;  // a câmera usa o mouse preso
        bool modal = false;   // uma tela tomou conta
        bool typing = false;  // o teclado escreve em um campo
        bool hovered = false; // o mouse está sobre um botão
        bool escapes = false; // o jogo usa o Esc
    };
    // Devolve se o mouse deve ficar preso. O clique que prende não chega ao jogo: some de input.
    bool update(Input& input, Now now);
    void reset() { *this = {}; }

private:
    bool released_ = false;
    bool modal_ = false;
    bool escape_ = false;
    bool click_ = false;
    bool swallowing_ = false;
};

} // namespace eng
