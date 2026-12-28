#include "check.h"

#include <engine/textures/pack.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

using namespace eng;

namespace {

// Lê um bloco no modo 6 do BC7, o único que packImage usa.
std::array<std::array<int, 4>, 16> decode(const std::byte* block) {
    constexpr std::array<int, 16> kWeights{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    int at = 0;
    const auto read = [&](int bits) {
        int value = 0;
        for (int i = 0; i < bits; ++i, ++at) value |= (std::to_integer<int>(block[at / 8]) >> (at % 8) & 1) << i;
        return value;
    };
    CHECK(read(7) == 64);
    std::array<std::array<int, 2>, 4> ends{};
    for (auto& channel : ends)
        for (int& end : channel) end = read(7) * 2;
    for (size_t end = 0; end < 2; ++end) {
        const int last = read(1);
        for (auto& channel : ends) channel[end] += last;
    }
    std::array<std::array<int, 4>, 16> texels{};
    for (size_t i = 0; i < 16; ++i) {
        const int weight = kWeights[static_cast<size_t>(read(i == 0 ? 3 : 4))];
        for (size_t c = 0; c < 4; ++c) texels[i][c] = (ends[c][0] * (64 - weight) + ends[c][1] * weight + 32) >> 6;
    }
    return texels;
}

template <class F>
ImageData draw(uint32_t width, uint32_t height, F&& color) { // color(x, y, canal)
    ImageData image{.size = {width, height}, .rgba = {}};
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x)
            for (uint32_t c = 0; c < 4; ++c) image.rgba.push_back(static_cast<std::byte>(color(x, y, c)));
    return image;
}

// A maior diferença entre a imagem e a primeira versão guardada.
int worst(const ImageData& image, const PackedImage& packed) {
    int most = 0;
    const uint32_t across = (image.size.width + 3) / 4;
    for (uint32_t y = 0; y < image.size.height; ++y) {
        for (uint32_t x = 0; x < image.size.width; ++x) {
            const auto texels = decode(packed.blocks.data() + size_t{(y / 4) * across + x / 4} * 16);
            for (size_t c = 0; c < 4; ++c) {
                const int real = std::to_integer<int>(image.rgba[(size_t{y} * image.size.width + x) * 4 + c]);
                most = std::max(most, std::abs(texels[y % 4 * 4 + x % 4][c] - real));
            }
        }
    }
    return most;
}

} // namespace

int main() {
    const ImageData smooth = draw(64, 32, [](uint32_t x, uint32_t y, uint32_t c) { return c == 3 ? 255u : c == 0 ? x * 3 : c == 1 ? 60 + y * 2 + x : 200 - x; });
    const PackedImage packed = packImage(smooth);
    CHECK(packed.size == smooth.size && packed.mips == 7); // 64 x 32 até 1 x 1
    CHECK(packed.blocks.size() == size_t{128 + 32 + 8 + 2 + 1 + 1 + 1} * 16);
    CHECK(worst(smooth, packed) <= 6);
    const ImageData flat = draw(5, 3, [](uint32_t, uint32_t, uint32_t c) { return std::array{12u, 200u, 77u, 255u}[c]; }); // sem ser múltiplo de 4
    CHECK(worst(flat, packImage(flat)) <= 1);
    const ImageData edge = draw(8, 8, [](uint32_t x, uint32_t, uint32_t c) { return c == 3 || x % 4 > 1 ? 255u : 0u; });
    CHECK(worst(edge, packImage(edge)) <= 1);
    const ImageData glass = draw(8, 8, [](uint32_t x, uint32_t, uint32_t c) { return c == 3 ? x * 30 : 128u; });
    CHECK(worst(glass, packImage(glass)) <= 6);

    // Preto e branco se misturam como luz: a metade dela é 188, não 128.
    const PackedImage board = packImage(draw(8, 8, [](uint32_t x, uint32_t y, uint32_t c) { return c == 3 || (x + y) % 2 ? 255u : 0u; }));
    CHECK(std::abs(decode(board.blocks.data() + 4 * 16)[0][0] - 188) <= 1);

    CHECK(throws<std::invalid_argument>([] { packImage({}); }));
    CHECK(throws<std::invalid_argument>([] { packImage({.size = {4, 4}, .rgba = std::vector<std::byte>(60)}); }));
    return testResult();
}
