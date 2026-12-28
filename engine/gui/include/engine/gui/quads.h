#pragma once
#include <engine/core/color.h>
#include <engine/gui/screen.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace eng {

// Uma figura de uma peça "quads". O formato binário está em docs/interface.md.
struct GuiQuad {
    enum class Blend : uint8_t { Cover, Add, Subtract };
    struct Corner {
        GuiPoint at;    // nas medidas de GuiElement::units
        GuiPoint image; // em pontos da imagem
        Color8 color;
    };

    std::array<Corner, 4> corners; // dois triângulos: 0 1 2 e 1 3 2
    uint16_t image = 0;            // a partir de 1, em GuiElement::images; 0 = só a cor
    Blend blend = Blend::Cover;
    bool bright = false; // nas cores, 128 vale 1, e 255, quase 2
};
inline constexpr size_t kGuiQuadBytes = 52;

// text: em base 64. Lança std::runtime_error se não for uma lista delas.
std::vector<GuiQuad> readGuiQuads(std::string_view text);

} // namespace eng
