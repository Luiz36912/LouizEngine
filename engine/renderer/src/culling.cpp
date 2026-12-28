#include "culling.h"

namespace eng {
namespace {

CullPlanes extract(const Mat4& m, bool nearPlane) {
    const auto& [a, b, c, d] = m.columns;
    const Vec4 x{a.x, b.x, c.x, d.x};
    const Vec4 y{a.y, b.y, c.y, d.y};
    const Vec4 z{a.z, b.z, c.z, d.z};
    const Vec4 w{a.w, b.w, c.w, d.w};
    const auto combine = [](Vec4 p, Vec4 q, float s) {
        const Vec4 r{p.x + q.x * s, p.y + q.y * s, p.z + q.z * s, p.w + q.w * s};
        const float inverse = 1.0f / length({r.x, r.y, r.z});
        return Vec4{r.x * inverse, r.y * inverse, r.z * inverse, r.w * inverse};
    };
    // Profundidade invertida: perto é z <= w, longe é z >= 0.
    return {combine(w, x, 1), combine(w, x, -1), combine(w, y, 1), combine(w, y, -1),
            nearPlane ? combine(w, z, -1) : combine(z, z, 0)};
}

} // namespace

CullPlanes cameraPlanes(const Mat4& viewProjection) { return extract(viewProjection, true); }
CullPlanes shadowPlanes(const Mat4& viewProjection) { return extract(viewProjection, false); }

uint32_t cull(std::span<const Vec4> spheres, const CullPlanes& planes, uint32_t* visible) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < spheres.size(); ++i) {
        const Vec4 sphere = spheres[i];
        bool inside = true;
        for (const Vec4& plane : planes)
            inside &= plane.x * sphere.x + plane.y * sphere.y + plane.z * sphere.z + plane.w >= -sphere.w;
        if (inside) visible[count++] = i;
    }
    return count;
}

} // namespace eng
