#pragma once
#include <engine/renderer/camera.h>

#include <cstdint>
#include <span>
#include <vector>

namespace eng {

// Divide o que a câmera vê em blocos, menores perto dela, e anota as lâmpadas que tocam cada
// um. Assim o custo por pixel depende das lâmpadas próximas, não do total.
class LampGrid {
public:
    static constexpr uint32_t kWidth = 16;
    static constexpr uint32_t kHeight = 9;
    static constexpr uint32_t kDepth = 24;
    static constexpr uint32_t kCells = kWidth * kHeight * kDepth;
    static constexpr uint32_t kCountBits = 12; // bloco = primeira posição << kCountBits | quantidade
    static constexpr size_t kMaxEntries = 1 << 18;
    // A profundidade z cai na camada floor(log2(z) * kSliceScale + kSliceBias).
    static constexpr float kNear = 1; // a primeira camada vai da câmera até um pouco depois daqui
    static constexpr float kFar = 256; // a última camada não tem fim
    static constexpr float kSliceScale = (kDepth - 1) / 8.0f; // log2(kFar / kNear) = 8
    static constexpr float kSliceBias = 1;

    // spheres: centro e alcance de cada lâmpada.
    void build(const Camera& camera, float aspect, std::span<const Vec4> spheres);

    std::span<const uint32_t> cells() const { return cells_; }     // [z][y][x], y para baixo
    std::span<const uint32_t> entries() const { return entries_; } // índices em spheres

private:
    template <class F>
    void visit(std::span<const Vec4> spheres, F&& cell) const;

    Camera camera_;
    float tanX_ = 1;
    float tanY_ = 1;
    std::vector<uint32_t> cells_;
    std::vector<uint32_t> entries_;
};

} // namespace eng
