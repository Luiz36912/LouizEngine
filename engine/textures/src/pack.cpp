#include <engine/textures/pack.h>

#include "bc7.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace eng {
namespace {

// Chama work(primeira, última) com pedaços das linhas, cada um em uma linha de execução.
template <class F>
void inParts(uint32_t rows, const F& work) {
    constexpr uint32_t kWorthIt = 64;
    const uint32_t parts = rows < kWorthIt ? 1 : std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
    const auto edge = [&](uint32_t part) { return static_cast<uint32_t>(uint64_t{rows} * part / parts); };
    std::vector<std::thread> others;
    for (uint32_t part = 1; part < parts; ++part)
        others.emplace_back([&, part] { work(edge(part), edge(part + 1)); });
    work(0, edge(1));
    for (std::thread& other : others) other.join();
}

// A média de pontos vizinhos é de luz, não dos números do sRGB: senão a imagem escurece com a distância.
struct LightTables {
    std::array<uint16_t, 256> light;
    std::array<uint8_t, 16384> number; // pelos 14 bits de cima da luz

    LightTables() {
        for (size_t i = 0; i < light.size(); ++i) {
            const double value = static_cast<double>(i) / 255;
            light[i] = static_cast<uint16_t>(std::lround((value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4)) * 65535));
        }
        for (size_t i = 0; i < number.size(); ++i) {
            const double value = (static_cast<double>(i) + 0.5) / static_cast<double>(number.size());
            number[i] = static_cast<uint8_t>(std::lround((value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1 / 2.4) - 0.055) * 255));
        }
    }
};

Extent2D halfOf(Extent2D size) { return {std::max(size.width / 2, 1u), std::max(size.height / 2, 1u)}; }

ImageData shrink(Extent2D size, std::span<const std::byte> source) {
    static const LightTables tables;
    ImageData result{.size = halfOf(size), .rgba = {}};
    result.rgba.resize(size_t{result.size.width} * result.size.height * 4);
    const size_t row = size_t{size.width} * 4;
    inParts(result.size.height, [&](uint32_t first, uint32_t last) {
        for (uint32_t y = first; y < last; ++y) {
            const std::byte* above = source.data() + size_t{std::min(y * 2, size.height - 1)} * row;
            const std::byte* below = source.data() + size_t{std::min(y * 2 + 1, size.height - 1)} * row;
            std::byte* target = result.rgba.data() + size_t{y} * result.size.width * 4;
            for (uint32_t x = 0; x < result.size.width; ++x, target += 4) {
                const size_t left = size_t{std::min(x * 2, size.width - 1)} * 4, right = size_t{std::min(x * 2 + 1, size.width - 1)} * 4;
                const auto at = [](const std::byte* line, size_t place) { return std::to_integer<size_t>(line[place]); };
                for (size_t c = 0; c < 3; ++c) {
                    const uint32_t sum = uint32_t{tables.light[at(above, left + c)]} + tables.light[at(above, right + c)] +
                                         tables.light[at(below, left + c)] + tables.light[at(below, right + c)];
                    target[c] = static_cast<std::byte>(tables.number[sum >> 4]); // 4 pontos de 16 bits
                }
                target[3] = static_cast<std::byte>((at(above, left + 3) + at(above, right + 3) + at(below, left + 3) + at(below, right + 3) + 2) / 4);
            }
        }
    });
    return result;
}

uint32_t blocksIn(uint32_t length) { return (length + 3) / 4; }
size_t bytesOf(Extent2D size) { return size_t{blocksIn(size.width)} * blocksIn(size.height) * kBlockBytes; }

void pack(Extent2D size, std::span<const std::byte> source, std::byte* target) {
    const uint32_t across = blocksIn(size.width);
    inParts(blocksIn(size.height), [&](uint32_t first, uint32_t last) {
        std::byte* block = target + size_t{first} * across * kBlockBytes;
        Texels texels;
        for (uint32_t y = first; y < last; ++y) {
            for (uint32_t x = 0; x < across; ++x, block += kBlockBytes) {
                for (uint32_t i = 0; i < 16; ++i) { // a borda se repete no que passar da imagem
                    const size_t px = std::min(x * 4 + i % 4, size.width - 1), py = std::min(y * 4 + i / 4, size.height - 1);
                    const std::byte* const point = source.data() + (py * size.width + px) * 4;
                    for (size_t c = 0; c < 4; ++c) texels[i][c] = std::to_integer<uint8_t>(point[c]);
                }
                encodeBc7(texels, block);
            }
        }
    });
}

} // namespace

PackedImage packImage(const ImageData& image) {
    if (image.size.empty() || image.rgba.size() != size_t{image.size.width} * image.size.height * 4)
        throw std::invalid_argument("imagem com tamanho que não confere com os dados");
    PackedImage packed{.size = image.size, .mips = static_cast<uint32_t>(std::bit_width(std::max(image.size.width, image.size.height))), .blocks = {}};
    size_t total = 0;
    Extent2D size = image.size;
    for (uint32_t mip = 0; mip < packed.mips; ++mip, size = halfOf(size)) total += bytesOf(size);
    packed.blocks.resize(total);

    pack(image.size, image.rgba, packed.blocks.data());
    size_t at = bytesOf(image.size);
    ImageData smaller;
    for (uint32_t mip = 1; mip < packed.mips; ++mip) {
        const ImageData& larger = mip == 1 ? image : smaller;
        ImageData next = shrink(larger.size, larger.rgba);
        smaller = std::move(next);
        pack(smaller.size, smaller.rgba, packed.blocks.data() + at);
        at += bytesOf(smaller.size);
    }
    return packed;
}

} // namespace eng
