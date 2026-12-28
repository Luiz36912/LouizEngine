#include "bc7.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace eng {
namespace {

constexpr std::array<int, 16> kWeights{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64}; // em 64 avos

using Channels = std::array<std::array<float, 16>, 4>; // um canal de cada vez, para o compilador usar SIMD
using Tone = std::array<float, 4>;
using Stored = std::array<int, 4>; // de 0 a 255, só valores que o formato guarda
using Shades = std::array<int, 16>;

struct Choice {
    Stored low{}, high{};
    Shades shades{};
    float error = std::numeric_limits<float>::max();
};

float square(float value) { return value * value; }

// Cada canal tem 7 bits, e o oitavo é o mesmo para os quatro.
Stored store(const Tone& tone, bool opaque) {
    Stored best{};
    float least = std::numeric_limits<float>::max();
    for (int last = opaque ? 1 : 0; last < 2; ++last) { // só o 1 dá alfa 255
        Stored stored{};
        float error = 0;
        for (size_t c = 0; c < 4; ++c) {
            const float half = (tone[c] - static_cast<float>(last)) / 2;
            stored[c] = static_cast<int>(std::clamp(half, 0.0f, 127.0f) + 0.5f) * 2 + last;
            error += square(static_cast<float>(stored[c]) - tone[c]);
        }
        if (error < least) {
            least = error;
            best = stored;
        }
    }
    return best;
}

// O tom de cada ponto entre as duas cores.
Choice shade(const Channels& points, const Stored& low, const Stored& high) {
    Choice choice{.low = low, .high = high, .shades = {}, .error = 0};
    Tone way{};
    float length = 0;
    for (size_t c = 0; c < 4; ++c) {
        way[c] = static_cast<float>(high[c] - low[c]);
        length += square(way[c]);
    }
    std::array<float, 16> along{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t i = 0; i < 16; ++i) along[i] += (points[c][i] - static_cast<float>(low[c])) * way[c];
    const float scale = length > 0 ? 15 / length : 0;
    for (size_t i = 0; i < 16; ++i) choice.shades[i] = static_cast<int>(std::clamp(along[i] * scale, 0.0f, 15.0f) + 0.5f);
    for (size_t c = 0; c < 4; ++c) {
        std::array<float, 16> tones;
        for (size_t i = 0; i < 16; ++i) tones[i] = static_cast<float>((low[c] * (64 - kWeights[i]) + high[c] * kWeights[i] + 32) >> 6);
        for (size_t i = 0; i < 16; ++i) choice.error += square(tones[static_cast<size_t>(choice.shades[i])] - points[c][i]);
    }
    return choice;
}

// As duas pontas da reta que melhor passa pelos pontos.
std::pair<Tone, Tone> line(const Channels& points) {
    Tone middle{};
    for (size_t c = 0; c < 4; ++c) {
        for (const float value : points[c]) middle[c] += value;
        middle[c] /= 16;
    }
    std::array<Tone, 4> spread{}; // covariância
    size_t widest = 0;
    for (size_t a = 0; a < 4; ++a) {
        for (size_t b = a; b < 4; ++b) {
            float sum = 0;
            for (size_t i = 0; i < 16; ++i) sum += (points[a][i] - middle[a]) * (points[b][i] - middle[b]);
            spread[a][b] = spread[b][a] = sum;
        }
        if (spread[a][a] > spread[widest][widest]) widest = a;
    }
    if (spread[widest][widest] < 1) return {middle, middle}; // cor lisa
    Tone way = spread[widest];
    for (int turn = 0; turn < 3; ++turn) {
        Tone next{};
        float most = 0;
        for (size_t a = 0; a < 4; ++a) {
            for (size_t b = 0; b < 4; ++b) next[a] += spread[a][b] * way[b];
            most = std::max(most, std::abs(next[a]));
        }
        for (size_t a = 0; a < 4; ++a) way[a] = next[a] / most;
    }
    float length = 0;
    for (const float value : way) length += square(value);
    std::array<float, 16> along{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t i = 0; i < 16; ++i) along[i] += (points[c][i] - middle[c]) * way[c];
    const auto [least, most] = std::ranges::minmax(along);
    Tone low{}, high{};
    for (size_t c = 0; c < 4; ++c) {
        low[c] = std::clamp(middle[c] + way[c] * least / length, 0.0f, 255.0f);
        high[c] = std::clamp(middle[c] + way[c] * most / length, 0.0f, 255.0f);
    }
    return {low, high};
}

// Com os tons já escolhidos, as duas cores que dão o menor erro.
std::pair<Tone, Tone> refine(const Channels& points, const Choice& choice) {
    float nearLow = 0, both = 0, nearHigh = 0;
    Tone fromLow{}, fromHigh{};
    for (size_t i = 0; i < 16; ++i) {
        const float high = static_cast<float>(kWeights[static_cast<size_t>(choice.shades[i])]) / 64, low = 1 - high;
        nearLow += low * low;
        both += low * high;
        nearHigh += high * high;
        for (size_t c = 0; c < 4; ++c) {
            fromLow[c] += low * points[c][i];
            fromHigh[c] += high * points[c][i];
        }
    }
    const float scale = nearLow * nearHigh - both * both;
    Tone low{}, high{};
    for (size_t c = 0; c < 4; ++c) {
        if (scale < 1e-4f) { // todos no mesmo tom
            low[c] = static_cast<float>(choice.low[c]);
            high[c] = static_cast<float>(choice.high[c]);
            continue;
        }
        low[c] = std::clamp((nearHigh * fromLow[c] - both * fromHigh[c]) / scale, 0.0f, 255.0f);
        high[c] = std::clamp((nearLow * fromHigh[c] - both * fromLow[c]) / scale, 0.0f, 255.0f);
    }
    return {low, high};
}

// Números de poucos bits, a partir do menos significativo.
class BitWriter {
public:
    void write(int value, int bits) {
        const auto number = static_cast<uint64_t>(value);
        words_[at_ / 64] |= number << (at_ % 64);
        if (at_ % 64 + bits > 64) words_[1] |= number >> (64 - at_ % 64);
        at_ += bits;
    }
    void copyTo(std::byte* target) const {
        for (size_t i = 0; i < kBlockBytes; ++i) target[i] = static_cast<std::byte>(words_[i / 8] >> (i % 8 * 8));
    }

private:
    std::array<uint64_t, 2> words_{};
    int at_ = 0;
};

} // namespace

void encodeBc7(const Texels& texels, std::byte* block) {
    Channels points;
    bool opaque = true;
    for (size_t i = 0; i < 16; ++i) {
        for (size_t c = 0; c < 4; ++c) points[c][i] = texels[i][c];
        opaque = opaque && texels[i][3] == 255;
    }
    const auto [low, high] = line(points);
    Choice best = shade(points, store(low, opaque), store(high, opaque));
    if (best.error > 0) {
        const auto [betterLow, betterHigh] = refine(points, best);
        const Choice other = shade(points, store(betterLow, opaque), store(betterHigh, opaque));
        if (other.error < best.error) best = other;
    }
    if (best.shades[0] > 7) { // o formato guarda um bit a menos do primeiro tom
        std::swap(best.low, best.high);
        for (int& one : best.shades) one = 15 - one;
    }

    BitWriter bits;
    bits.write(1 << 6, 7); // modo 6
    for (size_t c = 0; c < 4; ++c) {
        bits.write(best.low[c] >> 1, 7);
        bits.write(best.high[c] >> 1, 7);
    }
    bits.write(best.low[0] & 1, 1);
    bits.write(best.high[0] & 1, 1);
    for (size_t i = 0; i < 16; ++i) bits.write(best.shades[i], i == 0 ? 3 : 4);
    bits.copyTo(block);
}

} // namespace eng
