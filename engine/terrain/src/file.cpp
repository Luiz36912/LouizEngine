#include <engine/core/bytes.h>
#include <engine/terrain/file.h>

#include <cmath>
#include <stdexcept>

namespace eng {
namespace {

constexpr uint32_t kMagic = 0x54474E45; // "ENGT"
constexpr uint32_t kVersion = 1;
constexpr float kMaxHeight = 10000;

// Cada canal em pares de quantidade, menos 1, e valor: um canal sem pintura quase não ocupa espaço.
template <class Get>
void writeChannel(ByteWriter& out, size_t count, const Get& get) {
    for (size_t i = 0; i < count;) {
        const uint8_t value = get(i);
        size_t run = 1;
        while (run < 256 && i + run < count && get(i + run) == value) ++run;
        out.u8(static_cast<uint8_t>(run - 1));
        out.u8(value);
        i += run;
    }
}

template <class Set>
void readChannel(ByteReader& in, size_t count, const Set& set) {
    for (size_t i = 0; i < count;) {
        const size_t run = size_t{in.u8()} + 1;
        const uint8_t value = in.u8();
        if (in.failed() || i + run > count) return in.fail();
        for (size_t k = 0; k < run; ++k) set(i++, value);
    }
}

} // namespace

std::vector<std::byte> writeTerrain(const TerrainData& terrain) {
    ByteWriter out;
    out.u32(kMagic);
    out.u32(kVersion);
    out.u32(terrain.side());
    out.f32(terrain.cell());
    for (const float height : terrain.heights()) out.f32(height);
    for (const auto values : {terrain.ground(), terrain.plants()})
        for (size_t channel = 0; channel < TerrainData::kChannels; ++channel)
            writeChannel(out, values.size(), [&](size_t i) { return values[i][channel]; });
    return {out.data().begin(), out.data().end()};
}

TerrainData readTerrain(std::span<const std::byte> data) {
    ByteReader in(data);
    if (in.u32() != kMagic || in.failed()) throw std::runtime_error("não é um terreno");
    if (in.u32() != kVersion) throw std::runtime_error("terreno de outra versão da engine");
    const uint32_t side = in.u32();
    const float cell = in.f32();
    try {
        TerrainData terrain(side, cell);
        const uint32_t points = terrain.points();
        const size_t count = size_t{points} * points;
        if (in.remaining() < count * sizeof(float)) throw std::runtime_error("terreno incompleto");
        for (uint32_t z = 0; z < points; ++z)
            for (uint32_t x = 0; x < points; ++x) {
                const float height = in.f32();
                if (std::abs(height) > kMaxHeight) in.fail();
                terrain.height(x, z) = height;
            }
        const auto x = [&](size_t i) { return static_cast<uint32_t>(i % points); };
        const auto z = [&](size_t i) { return static_cast<uint32_t>(i / points); };
        for (size_t channel = 0; channel < TerrainData::kChannels; ++channel)
            readChannel(in, count, [&](size_t i, uint8_t value) { terrain.ground(x(i), z(i))[channel] = value; });
        for (size_t channel = 0; channel < TerrainData::kChannels; ++channel)
            readChannel(in, count, [&](size_t i, uint8_t value) { terrain.plants(x(i), z(i))[channel] = value; });
        if (in.failed() || in.remaining() > 0) throw std::runtime_error("terreno corrompido");
        terrain.changed(terrain.whole());
        return terrain;
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }
}

} // namespace eng
