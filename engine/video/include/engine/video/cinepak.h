#pragma once
#include <engine/core/image.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace eng {

// Decodifica o Cinepak, comum em vídeos dos anos 90. Cada quadro muda só partes do anterior: é preciso passar por todos.
class CinepakDecoder {
public:
    explicit CinepakDecoder(Extent2D size); // de 1 a 8192 por lado

    // Lança std::runtime_error se os dados estiverem errados; a imagem fica com o que deu para ler.
    void decode(std::span<const std::byte> frame);
    const ImageData& image() const { return image_; }

private:
    using Cell = std::array<uint32_t, 4>; // 2 x 2 pontos: os dois de cima e os dois de baixo
    using Book = std::array<Cell, 256>;
    struct Strip {
        Book smooth{}; // cada ponto vira 2 x 2 na imagem
        Book sharp{};
    };
    void drawBlocks(std::span<const std::byte> data, uint32_t kind, const Strip& strip, uint32_t top, uint32_t bottom);
    void put(uint32_t x, uint32_t y, uint32_t color);

    ImageData image_;
    std::vector<Strip> strips_;
};

} // namespace eng
