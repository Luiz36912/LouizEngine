#include "lamp_grid.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace eng {
namespace {

float sliceStart(uint32_t slice) {
    return std::exp2((static_cast<float>(slice) - LampGrid::kSliceBias) / LampGrid::kSliceScale);
}

uint32_t sliceOf(float depth) {
    const float slice = std::log2(std::max(depth, 1e-3f)) * LampGrid::kSliceScale + LampGrid::kSliceBias;
    return static_cast<uint32_t>(std::clamp(slice, 0.0f, static_cast<float>(LampGrid::kDepth - 1)));
}

// Colunas (ou linhas) que [low, high], a distâncias entre near e far, ocupa na tela. Vazio se first > last.
std::pair<int, int> span(float low, float high, float near, float far, float tangent, uint32_t cells) {
    const float left = std::min(low / near, low / far) / tangent;
    const float right = std::max(high / near, high / far) / tangent;
    const auto count = static_cast<float>(cells);
    const auto cell = [&](float ndc) { return std::floor((std::clamp(ndc, -2.0f, 2.0f) * 0.5f + 0.5f) * count); };
    return {static_cast<int>(std::max(cell(left), 0.0f)), static_cast<int>(std::min(cell(right), count - 1))};
}

} // namespace

template <class F>
void LampGrid::visit(std::span<const Vec4> spheres, F&& cell) const {
    const Vec3 forward = camera_.forward();
    const Vec3 right = camera_.right();
    const Vec3 up = cross(right, forward);
    for (uint32_t i = 0; i < spheres.size(); ++i) {
        const float radius = spheres[i].w;
        const Vec3 offset = Vec3{spheres[i].x, spheres[i].y, spheres[i].z} - camera_.position;
        const Vec3 center{dot(offset, right), -dot(offset, up), dot(offset, forward)};
        const float nearest = std::max(center.z - radius, camera_.nearPlane);
        const float farthest = center.z + radius;
        if (farthest <= nearest) continue;

        const uint32_t last = sliceOf(farthest);
        for (uint32_t slice = sliceOf(nearest); slice <= last; ++slice) {
            const float from = slice == 0 ? nearest : std::max(nearest, sliceStart(slice));
            const float to = slice == kDepth - 1 ? farthest : std::min(farthest, sliceStart(slice + 1));
            // Dentro da camada, a esfera cabe no círculo do seu ponto mais largo.
            const float away = center.z - std::clamp(center.z, from, std::max(from, to));
            const float wide = std::sqrt(std::max(radius * radius - away * away, 0.0f));
            const auto [x0, x1] = span(center.x - wide, center.x + wide, from, std::max(from, to), tanX_, kWidth);
            const auto [y0, y1] = span(center.y - wide, center.y + wide, from, std::max(from, to), tanY_, kHeight);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    cell((slice * kHeight + static_cast<uint32_t>(y)) * kWidth + static_cast<uint32_t>(x), i);
        }
    }
}

void LampGrid::build(const Camera& camera, float aspect, std::span<const Vec4> spheres) {
    camera_ = camera;
    tanY_ = std::tan(camera.fovY * 0.5f);
    tanX_ = tanY_ * aspect;

    cells_.assign(kCells, 0);
    visit(spheres, [&](uint32_t cell, uint32_t) { ++cells_[cell]; });

    constexpr uint32_t kMaxCount = (1u << kCountBits) - 1;
    uint32_t total = 0;
    for (uint32_t& cell : cells_) { // de quantidade para posição, ainda vazia
        const uint32_t count = std::min({cell, kMaxCount, static_cast<uint32_t>(kMaxEntries) - total});
        cell = total << kCountBits;
        total += count;
    }
    entries_.resize(total);
    visit(spheres, [&](uint32_t cell, uint32_t sphere) {
        const uint32_t next = (cells_[cell] >> kCountBits) + (cells_[cell] & kMaxCount);
        const uint32_t end = cell + 1 < kCells ? cells_[cell + 1] >> kCountBits : total;
        if (next >= end) return; // passou do limite total
        entries_[next] = sphere;
        ++cells_[cell];
    });
}

} // namespace eng
