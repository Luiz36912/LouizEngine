#pragma once
#include <cstdint>

namespace eng {

// Sorteio que depende só das entradas: o servidor e todos os clientes chegam ao mesmo número.
inline uint32_t hash(uint32_t x, uint32_t z, uint32_t seed) {
    uint32_t h = x * 0x8DA6B343u ^ z * 0xD8163841u ^ seed * 0xCB1AB31Fu;
    h = (h ^ h >> 16) * 0x7FEB352Du;
    h = (h ^ h >> 15) * 0x846CA68Bu;
    return h ^ h >> 16;
}
inline float unitHash(uint32_t x, uint32_t z, uint32_t seed) { // de 0 a menos de 1
    return static_cast<float>(hash(x, z, seed) >> 8) / 16777216.0f;
}

} // namespace eng
