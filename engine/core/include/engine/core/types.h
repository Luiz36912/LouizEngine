#pragma once
#include <cstdint>

namespace eng {

struct Extent2D {
    uint32_t width = 0;
    uint32_t height = 0;

    bool empty() const { return width == 0 || height == 0; }
    bool operator==(const Extent2D&) const = default;
};

// Janela da plataforma, opaca para quem não é backend gráfico.
struct NativeWindow {
    void* handle = nullptr; // SDL_Window*
};

} // namespace eng
