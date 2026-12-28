#pragma once
#include <algorithm>
#include <cmath>
#include <numbers>

// Convenções: mundo destro com Y para cima; a câmera olha para -Z.
// Matrizes por colunas (M * v). Profundidade invertida: 1 perto, 0 longe.
namespace eng {

constexpr float radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180.0f; }

struct Vec3 {
    float x = 0, y = 0, z = 0;
    bool operator==(const Vec3&) const = default;
};

constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
constexpr Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
constexpr Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
constexpr Vec3& operator+=(Vec3& a, Vec3 b) { return a = a + b; }
constexpr float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(Vec3 v) { return v * (1.0f / length(v)); }

struct Box { // alinhada aos eixos
    Vec3 min;
    Vec3 max;
};

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 0;
};

constexpr Vec4 toVec4(Vec3 v, float w) { return {v.x, v.y, v.z, w}; }

// Rotação unitária; o valor padrão é a identidade.
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    bool operator==(const Quat&) const = default;
};

inline Quat axisAngle(Vec3 unitAxis, float angle) {
    const Vec3 v = unitAxis * std::sin(angle * 0.5f);
    return {v.x, v.y, v.z, std::cos(angle * 0.5f)};
}
constexpr Quat operator*(Quat a, Quat b) { // aplica b, depois a
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
constexpr Quat inverse(Quat q) { return {-q.x, -q.y, -q.z, q.w}; } // de rotação unitária
constexpr Vec3 rotate(Quat q, Vec3 v) {
    const Vec3 axis{q.x, q.y, q.z};
    const Vec3 t = cross(axis, v) * 2.0f;
    return v + t * q.w + cross(axis, t);
}

// Ângulos em graus: gira em Z, depois em X, depois em Y (o eixo vertical).
inline Quat fromEuler(Vec3 degrees) {
    return axisAngle({0, 1, 0}, radians(degrees.y)) * axisAngle({1, 0, 0}, radians(degrees.x)) *
           axisAngle({0, 0, 1}, radians(degrees.z));
}
// Inversa de fromEuler(), para q unitário.
inline Vec3 toEuler(Quat q) {
    const Vec3 side = rotate(q, {1, 0, 0});
    const Vec3 up = rotate(q, {0, 1, 0});
    const Vec3 back = rotate(q, {0, 0, 1});
    const float x = std::asin(std::clamp(-back.y, -1.0f, 1.0f));
    if (std::abs(back.y) > 0.9999f) return Vec3{x, std::atan2(-side.z, side.x), 0} * (1 / radians(1)); // olhando a prumo
    return Vec3{x, std::atan2(back.x, back.z), std::atan2(side.y, up.y)} * (1 / radians(1));
}
inline Quat normalize(Quat q) {
    const float inverse = 1.0f / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x * inverse, q.y * inverse, q.z * inverse, q.w * inverse};
}
// Mistura pelo caminho mais curto; t = 0 devolve a, t = 1 devolve b.
inline Quat blend(Quat a, Quat b, float t) {
    const float side = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t;
    const float rest = 1 - t;
    return normalize(Quat{a.x * rest + b.x * side, a.y * rest + b.y * side, a.z * rest + b.z * side,
                          a.w * rest + b.w * side});
}
constexpr Vec3 blend(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

struct Mat4 {
    Vec4 columns[4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
};

constexpr Vec4 operator*(const Mat4& m, Vec4 v) {
    const auto& [a, b, c, d] = m.columns;
    return {a.x * v.x + b.x * v.y + c.x * v.z + d.x * v.w, a.y * v.x + b.y * v.y + c.y * v.z + d.y * v.w,
            a.z * v.x + b.z * v.y + c.z * v.z + d.z * v.w, a.w * v.x + b.w * v.y + c.w * v.z + d.w * v.w};
}
constexpr Mat4 operator*(const Mat4& a, const Mat4& b) {
    return {{a * b.columns[0], a * b.columns[1], a * b.columns[2], a * b.columns[3]}};
}

constexpr Mat4 compose(Vec3 position, Quat rotation, Vec3 scale) {
    return {{toVec4(rotate(rotation, {scale.x, 0, 0}), 0), toVec4(rotate(rotation, {0, scale.y, 0}), 0),
             toVec4(rotate(rotation, {0, 0, scale.z}), 0), toVec4(position, 1)}};
}

// As três primeiras linhas de uma Mat4 cuja última é 0 0 0 1: move, gira e estica.
struct Mat3x4 {
    Vec4 rows[3]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
};
constexpr Vec3 transformPoint(const Mat3x4& m, Vec3 p) {
    const auto row = [&](const Vec4& r) { return r.x * p.x + r.y * p.y + r.z * p.z + r.w; };
    return {row(m.rows[0]), row(m.rows[1]), row(m.rows[2])};
}
constexpr Vec3 transformDirection(const Mat3x4& m, Vec3 d) {
    const auto row = [&](const Vec4& r) { return r.x * d.x + r.y * d.y + r.z * d.z; };
    return {row(m.rows[0]), row(m.rows[1]), row(m.rows[2])};
}
constexpr Mat3x4 operator*(const Mat3x4& a, const Mat3x4& b) {
    Mat3x4 result;
    for (int i = 0; i < 3; ++i) {
        const Vec4& r = a.rows[i];
        const auto& [x, y, z] = b.rows;
        result.rows[i] = {r.x * x.x + r.y * y.x + r.z * z.x, r.x * x.y + r.y * y.y + r.z * z.y,
                          r.x * x.z + r.y * y.z + r.z * z.z, r.x * x.w + r.y * y.w + r.z * z.w + r.w};
    }
    return result;
}
constexpr Vec3 column(const Mat3x4& m, int i) { // 0 a 2: eixos; 3: posição
    const auto part = [&](const Vec4& r) { return i == 0 ? r.x : i == 1 ? r.y : i == 2 ? r.z : r.w; };
    return {part(m.rows[0]), part(m.rows[1]), part(m.rows[2])};
}
constexpr Mat3x4 fromColumns(Vec3 x, Vec3 y, Vec3 z, Vec3 position) {
    return {{{x.x, y.x, z.x, position.x}, {x.y, y.y, z.y, position.y}, {x.z, y.z, z.z, position.z}}};
}
constexpr Mat3x4 composeAffine(Vec3 position, Quat rotation, Vec3 scale) {
    return fromColumns(rotate(rotation, {scale.x, 0, 0}), rotate(rotation, {0, scale.y, 0}),
                       rotate(rotation, {0, 0, scale.z}), position);
}
constexpr bool mirrors(const Mat3x4& m) { return dot(cross(column(m, 0), column(m, 1)), column(m, 2)) < 0; }

// Rotação de três eixos unitários e perpendiculares entre si.
inline Quat fromAxes(Vec3 x, Vec3 y, Vec3 z) {
    const float trace = x.x + y.y + z.z;
    Quat q;
    if (trace > 0) q = {y.z - z.y, z.x - x.z, x.y - y.x, 1 + trace};
    else if (x.x > y.y && x.x > z.z) q = {1 + x.x - y.y - z.z, x.y + y.x, z.x + x.z, y.z - z.y};
    else if (y.y > z.z) q = {x.y + y.x, 1 + y.y - x.x - z.z, y.z + z.y, z.x - x.z};
    else q = {z.x + x.z, y.z + z.y, 1 + z.z - x.x - y.y, x.y - y.x};
    return normalize(q);
}
// Inversa de composeAffine(). Inclinações se perdem; com um eixo zerado, a rotação é a identidade.
inline void decompose(const Mat3x4& m, Vec3& position, Quat& rotation, Vec3& scale) {
    const Vec3 x = column(m, 0), y = column(m, 1), z = column(m, 2);
    position = column(m, 3);
    scale = {mirrors(m) ? -length(x) : length(x), length(y), length(z)};
    if (std::abs(scale.x * scale.y * scale.z) < 1e-20f) rotation = {};
    else rotation = fromAxes(x * (1 / scale.x), y * (1 / scale.y), z * (1 / scale.z));
}

// Matriz de visão a partir da posição e da direção (unitária) do olhar.
inline Mat4 lookTo(Vec3 eye, Vec3 forward, Vec3 up) {
    const Vec3 right = normalize(cross(forward, up));
    const Vec3 top = cross(right, forward);
    return {{{right.x, top.x, -forward.x, 0},
             {right.y, top.y, -forward.y, 0},
             {right.z, top.z, -forward.z, 0},
             {-dot(right, eye), -dot(top, eye), dot(forward, eye), 1}}};
}

// Perspectiva sem limite de distância.
inline Mat4 perspective(float fovY, float aspect, float nearPlane) {
    const float f = 1.0f / std::tan(fovY * 0.5f);
    return {{{f / aspect, 0, 0, 0}, {0, f, 0, 0}, {0, 0, 0, -1}, {0, 0, nearPlane, 0}}};
}

constexpr Mat4 orthographic(float halfWidth, float halfHeight, float nearPlane, float farPlane) {
    const float range = 1.0f / (farPlane - nearPlane);
    return {{{1 / halfWidth, 0, 0, 0}, {0, 1 / halfHeight, 0, 0}, {0, 0, range, 0}, {0, 0, farPlane * range, 1}}};
}

} // namespace eng
