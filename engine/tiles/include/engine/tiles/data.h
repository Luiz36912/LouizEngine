#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace eng {

// Como um bloco barra quem encosta nele.
enum class TileKind : uint8_t {
    Air,       // só desenho
    Solid,
    Platform,  // só por cima: dá para pular através dela, de baixo
    RampRight, // sobe para a direita
    RampLeft,  // sobe para a esquerda
};
inline constexpr size_t kTileKinds = 5;

// Um mapa de blocos: uma grade em que cada casa mostra um pedaço da mesma imagem. A casa (0, 0) é a de baixo, à
// esquerda. Os blocos são numerados a partir de 1, da esquerda para a direita e de cima para baixo na imagem.
class TileMapData {
public:
    static constexpr uint32_t kMaxSide = 2048;
    static constexpr uint32_t kMaxTiles = 4096;

    // Vazio. columns e rows: como a imagem é dividida. Lança std::invalid_argument.
    TileMapData(uint32_t width, uint32_t height, std::string image, uint32_t columns, uint32_t rows);

    uint32_t width() const { return width_; } // em casas
    uint32_t height() const { return height_; }
    const std::string& image() const { return image_; } // PNG da pasta assets
    uint32_t columns() const { return columns_; }
    uint32_t rows() const { return rows_; }
    uint32_t tiles() const { return columns_ * rows_; }

    bool contains(int x, int y) const {
        return x >= 0 && y >= 0 && x < static_cast<int>(width_) && y < static_cast<int>(height_);
    }
    // Número do bloco; 0 = nada, inclusive fora do mapa.
    uint16_t tile(int x, int y) const { return contains(x, y) ? cells_[at(x, y)] : uint16_t{0}; }
    TileKind kindOf(uint16_t tile) const { return tile == 0 ? TileKind::Air : kinds_[tile - 1u]; }
    TileKind kind(int x, int y) const { return kindOf(tile(x, y)); }
    std::span<const uint16_t> cells() const { return cells_; } // fileiras de baixo para cima

    // Fora do mapa e números que não existem não têm efeito. Mudam revision().
    void setTile(int x, int y, uint16_t tile);
    void setKind(uint16_t tile, TileKind kind);
    void resize(uint32_t width, uint32_t height); // o canto de baixo, à esquerda, fica no lugar
    void setImage(std::string image, uint32_t columns, uint32_t rows); // blocos que deixam de existir somem

    // Número deste conteúdo; nenhum outro mapa tem o mesmo.
    uint64_t revision() const { return revision_; }

private:
    size_t at(int x, int y) const { return static_cast<size_t>(y) * width_ + static_cast<size_t>(x); }
    void changed();

    uint32_t width_;
    uint32_t height_;
    std::string image_;
    uint32_t columns_;
    uint32_t rows_;
    std::vector<uint16_t> cells_;
    std::vector<TileKind> kinds_; // por número de bloco, menos 1
    uint64_t revision_ = 0;
};

} // namespace eng
