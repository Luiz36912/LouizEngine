#include "light_probes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace eng {
namespace {

constexpr float kSteadyBlend = 0.3f; // lâmpadas que tremulam não fazem a luz indireta pular

int32_t wrap(int32_t value, int32_t size) { return (value % size + size) % size; }

Vec3 inSpacings(int32_t x, int32_t y, int32_t z) {
    return Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} + LightProbes::kShift;
}

} // namespace

LightProbes::LightProbes() : probes_(kCount) {}

uint32_t LightProbes::slotOf(uint32_t level, int32_t x, int32_t y, int32_t z) {
    return level * kPerLevel + static_cast<uint32_t>((wrap(z, kWidth) * kHeight + wrap(y, kHeight)) * kWidth + wrap(x, kWidth));
}

void LightProbes::forget() {
    probes_.assign(kCount, {});
    unsettled_ = kCount;
}

void LightProbes::refresh() {
    for (Probe& probe : probes_) {
        if (probe.measures == 0) continue;
        if (probe.measures >= kSettled) ++unsettled_;
        probe.measures = 1;
        probe.hurried = true;
    }
}

void LightProbes::move(Vec3 eye) {
    cleared_.clear();
    for (uint32_t i = 0; i < kLevels; ++i) {
        const float spacing = kSpacing[i];
        const auto first = [&](float v, float shift, int32_t size) { return static_cast<int32_t>(std::lround(v / spacing - shift)) - size / 2; };
        const Level level{first(eye.x, kShift.x, kWidth), first(eye.y, kShift.y, kHeight), first(eye.z, kShift.z, kWidth), spacing};
        const Level& old = levels_[i];
        const bool same = level.x == old.x && level.y == old.y && level.z == old.z;
        levels_[i] = level;
        if (same && probes_[slotOf(i, level.x, level.y, level.z)].x != INT32_MIN) continue;
        for (int32_t z = level.z; z < level.z + kWidth; ++z)
            for (int32_t y = level.y; y < level.y + kHeight; ++y)
                for (int32_t x = level.x; x < level.x + kWidth; ++x) {
                    const uint32_t slot = slotOf(i, x, y, z);
                    Probe& probe = probes_[slot];
                    if (probe.x == x && probe.y == y && probe.z == z) continue;
                    if (probe.measures >= kSettled) ++unsettled_;
                    probe = {.x = x, .y = y, .z = z};
                    cleared_.push_back(slot);
                }
    }
}

std::span<const LightProbes::Turn> LightProbes::next(Vec3 eye, uint32_t count) {
    ranked_.clear();
    turns_.clear();
    ++turn_;
    for (uint32_t slot = 0; slot < kCount; ++slot) {
        const Probe& probe = probes_[slot];
        if (probe.x == INT32_MIN) continue;
        const float spacing = kSpacing[slot / kPerLevel];
        const float distance = length(inSpacings(probe.x, probe.y, probe.z) - eye * (1 / spacing)); // em espaçamentos: as grades crescem juntas
        const auto waited = static_cast<float>(turn_ - probe.last);
        float score = waited * (slot < kPerLevel ? 3.0f : 1.0f) / (4 + distance);
        if (probe.measures == 0) score = 4e6f - distance;
        else if (probe.measures < kSettled) score = (probe.hurried ? 3e6f : 2e6f) - distance - static_cast<float>(probe.measures) * 1e5f;
        ranked_.push_back({score, slot});
    }
    const size_t kept = std::min<size_t>(count, ranked_.size());
    std::ranges::partial_sort(ranked_, ranked_.begin() + static_cast<std::ptrdiff_t>(kept), [](const Ranked& a, const Ranked& b) {
        return a.score != b.score ? a.score > b.score : a.slot < b.slot;
    });
    for (size_t i = 0; i < kept; ++i) {
        const Probe& probe = probes_[ranked_[i].slot];
        turns_.push_back({ranked_[i].slot, inSpacings(probe.x, probe.y, probe.z) * kSpacing[ranked_[i].slot / kPerLevel], probe.measures < kSettled ? 1 : kSteadyBlend});
    }
    return turns_;
}

void LightProbes::measured(const Turn& turn) {
    Probe& probe = probes_[turn.slot];
    probe.last = turn_;
    if (probe.measures >= kSettled) return;
    if (++probe.measures == kSettled) {
        --unsettled_;
        probe.hurried = false;
    }
}

uint32_t facesTouched(Vec3 offset, float radius) {
    const float slack = radius * 1.41422f; // os lados de cada face ficam a 45 graus
    const float x = std::abs(offset.x), y = std::abs(offset.y), z = std::abs(offset.z);
    const auto pair = [&](float along, float across, uint32_t bits) {
        return (along + slack >= across ? bits & 0x15u : 0u) | (slack - along >= across ? bits & 0x2Au : 0u);
    };
    return pair(offset.x, std::max(y, z), 0x03) | pair(offset.y, std::max(x, z), 0x0C) | pair(offset.z, std::max(x, y), 0x30);
}

} // namespace eng
