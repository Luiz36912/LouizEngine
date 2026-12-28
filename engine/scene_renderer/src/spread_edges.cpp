#include "spread_edges.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace eng {

void spreadEdges(ImageData& image) {
    const auto width = static_cast<int>(image.size.width), height = static_cast<int>(image.size.height);
    const auto at = [&](int x, int y) { return static_cast<size_t>(y) * image.size.width + static_cast<size_t>(x); };
    const auto pixel = [&](size_t i) { return image.rgba.data() + i * 4; };
    const size_t count = size_t{image.size.width} * image.size.height;
    std::vector<uint8_t> known(count); // 1 = tem cor; 2 = na fila
    size_t missing = 0;
    for (size_t i = 0; i < count; ++i) {
        known[i] = pixel(i)[3] != std::byte{0} ? 1 : 0;
        missing += known[i] == 0;
    }
    if (missing == 0 || missing == count) return;

    std::vector<size_t> ring, next; // os pontos a colorir nesta volta e na seguinte
    const auto around = [&](size_t i, const auto& use) {
        const int x = static_cast<int>(i % image.size.width), y = static_cast<int>(i / image.size.width);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx != 0 || dy != 0) && x + dx >= 0 && y + dy >= 0 && x + dx < width && y + dy < height) use(at(x + dx, y + dy));
    };
    const auto queue = [&](size_t i, std::vector<size_t>& list) {
        around(i, [&](size_t other) {
            if (known[other] != 0) return;
            known[other] = 2;
            list.push_back(other);
        });
    };
    for (size_t i = 0; i < count; ++i)
        if (known[i] == 1) queue(i, ring);
    while (!ring.empty()) {
        for (const size_t i : ring) {
            std::array<uint32_t, 3> sum{};
            uint32_t found = 0;
            around(i, [&](size_t other) {
                if (known[other] != 1) return;
                for (size_t channel = 0; channel < 3; ++channel) sum[channel] += std::to_integer<uint32_t>(pixel(other)[channel]);
                ++found;
            });
            for (size_t channel = 0; channel < 3; ++channel) pixel(i)[channel] = static_cast<std::byte>(sum[channel] / found);
        }
        for (const size_t i : ring) known[i] = 1;
        next.clear();
        for (const size_t i : ring) queue(i, next);
        ring.swap(next);
    }
}

} // namespace eng
