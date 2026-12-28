#include <engine/assets/mesh.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace eng {

uint32_t packNormal(Vec3 n) {
    const auto pack = [](float value) {
        return static_cast<uint32_t>(static_cast<uint8_t>(
            static_cast<int8_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * 127.0f))));
    };
    return pack(n.x) | pack(n.y) << 8 | pack(n.z) << 16;
}

Vec3 unpackNormal(uint32_t packed) {
    const auto part = [&](int shift) {
        return static_cast<float>(static_cast<int8_t>(static_cast<uint8_t>(packed >> shift))) / 127.0f;
    };
    return {part(0), part(8), part(16)};
}

uint32_t packNormalChange(Vec3 change) { // 10 bits por eixo
    const auto pack = [](float value) { return static_cast<uint32_t>(std::lround(std::clamp(value, -2.0f, 2.0f) * (511 / 2.0f))) & 0x3FF; };
    return pack(change.x) | pack(change.y) << 10 | pack(change.z) << 20;
}

Vec3 unpackNormalChange(uint32_t packed) {
    const auto part = [&](int shift) { return static_cast<float>(static_cast<int32_t>(packed << shift) >> 22) * (2.0f / 511); };
    return {part(22), part(12), part(2)};
}

MeshData makeCube() {
    MeshData mesh;
    // Para cada face, u x v = normal (sentido anti-horário); nas laterais v aponta
    // para cima, para a textura não ficar deitada.
    struct Face {
        Vec3 normal, u, v;
    };
    constexpr Face faces[] = {
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}, {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
    };
    for (const Face& face : faces) {
        const auto base = static_cast<uint32_t>(mesh.vertices.size());
        const uint32_t normal = packNormal(face.normal);
        for (const auto [u, v] : {std::pair{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}})
            mesh.vertices.push_back({face.normal * 0.5f + face.u * u + face.v * v, normal, u + 0.5f, 0.5f - v});
        for (const uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.indices.push_back(base + index);
    }
    return mesh;
}

} // namespace eng
