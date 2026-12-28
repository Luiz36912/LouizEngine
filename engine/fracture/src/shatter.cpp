#include <engine/fracture/shatter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <tuple>
#include <utility>

namespace eng {
namespace {

struct Corner {
    Vec3 position;
    Vec3 normal;
    float u = 0, v = 0;
};
struct Triangle {
    std::array<Corner, 3> corners;
    size_t mesh = 0; // em meshes; o último é o lado de dentro
};
struct Plane { // fica o que está do lado contrário ao da normal
    Vec3 normal;
    float distance = 0;
};
using Edge = std::pair<Vec3, Vec3>;

Corner between(const Corner& a, const Corner& b, float t) {
    return {blend(a.position, b.position, t), blend(a.normal, b.normal, t), a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t};
}

// Corta e guarda em cuts as arestas novas, no sentido que fecha a face.
void clip(std::vector<Triangle>& triangles, const Plane& plane, std::vector<Edge>& cuts) {
    static thread_local std::vector<Triangle> kept;
    kept.clear();
    cuts.clear();
    for (const Triangle& triangle : triangles) {
        std::array<float, 3> side{};
        int out = 0;
        for (size_t i = 0; i < 3; ++i) {
            side[i] = dot(triangle.corners[i].position, plane.normal) - plane.distance;
            out += side[i] > 0;
        }
        if (out == 3) continue;
        if (out == 0) {
            kept.push_back(triangle);
            continue;
        }
        // Começa pelo canto que está sozinho de um dos lados.
        size_t lone = 0;
        while ((side[lone] > 0) != (out == 1)) ++lone;
        const Corner& a = triangle.corners[lone];
        const Corner& b = triangle.corners[(lone + 1) % 3];
        const Corner& c = triangle.corners[(lone + 2) % 3];
        const float sa = side[lone], sb = side[(lone + 1) % 3], sc = side[(lone + 2) % 3];
        const Corner ab = between(a, b, sa / (sa - sb));
        const Corner ac = between(a, c, sa / (sa - sc));
        if (out == 2) {
            kept.push_back({{a, ab, ac}, triangle.mesh});
            cuts.emplace_back(ac.position, ab.position);
        } else {
            kept.push_back({{ab, b, c}, triangle.mesh});
            kept.push_back({{ab, c, ac}, triangle.mesh});
            cuts.emplace_back(ab.position, ac.position);
        }
    }
    triangles.swap(kept);
}

// Fecha o corte: cada contorno vira um leque em volta do próprio meio.
void close(std::vector<Triangle>& triangles, const Plane& plane, const std::vector<Edge>& cuts, size_t inside) {
    if (cuts.empty()) return;
    using Key = std::tuple<long, long, long>;
    constexpr float kGrid = 5000;
    std::map<Key, size_t> points;
    std::vector<size_t> group; // de cada ponto; union-find
    const auto root = [&](size_t i) {
        while (group[i] != i) i = group[i] = group[group[i]];
        return i;
    };
    const auto point = [&](Vec3 p) {
        const auto [found, added] = points.try_emplace({std::lround(p.x * kGrid), std::lround(p.y * kGrid), std::lround(p.z * kGrid)}, group.size());
        if (added) group.push_back(group.size());
        return found->second;
    };
    std::vector<size_t> owner;
    for (const auto& [a, b] : cuts) {
        const size_t first = point(a), second = point(b); // point() pode aumentar group
        group[root(second)] = root(first);
        owner.push_back(first);
    }
    struct Middle {
        Vec3 sum;
        float weight = 0;
    };
    std::vector<Middle> middles(group.size());
    for (size_t i = 0; i < cuts.size(); ++i) {
        const float weight = length(cuts[i].second - cuts[i].first) + 1e-9f;
        Middle& middle = middles[root(owner[i])];
        middle.sum += (cuts[i].first + cuts[i].second) * (0.5f * weight);
        middle.weight += weight;
    }
    const Vec3 across = normalize(cross(plane.normal, std::abs(plane.normal.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
    const Vec3 along = cross(plane.normal, across);
    const auto corner = [&](Vec3 p) { return Corner{p, plane.normal, dot(p, across), dot(p, along)}; };
    for (size_t i = 0; i < cuts.size(); ++i) {
        const Middle& middle = middles[root(owner[i])];
        triangles.push_back({{corner(middle.sum * (1 / middle.weight)), corner(cuts[i].first), corner(cuts[i].second)}, inside});
    }
}

} // namespace

std::vector<Shard> shatter(std::span<const MeshData> meshes, Vec3 scale, uint32_t pieces, uint32_t seed) {
    std::vector<Triangle> whole;
    constexpr float kFar = std::numeric_limits<float>::max();
    Vec3 low{kFar, kFar, kFar}, high{-kFar, -kFar, -kFar};
    const auto one = [](float s) { return s != 0 ? 1 / s : 0; };
    const Vec3 bend{one(scale.x), one(scale.y), one(scale.z)}; // as normais esticam ao contrário
    const bool mirrored = scale.x * scale.y * scale.z < 0;
    for (size_t mesh = 0; mesh < meshes.size(); ++mesh) {
        const MeshData& data = meshes[mesh];
        for (size_t i = 0; i + 2 < data.indices.size(); i += 3) {
            Triangle triangle{.corners = {}, .mesh = mesh};
            for (size_t k = 0; k < 3; ++k) {
                const Vertex& vertex = data.vertices[data.indices[i + (mirrored ? 2 - k : k)]];
                const Vec3 p = vertex.position * scale;
                const Vec3 n = unpackNormal(vertex.normal) * bend;
                triangle.corners[k] = {p, length(n) > 0 ? normalize(n) : Vec3{0, 1, 0}, vertex.u, vertex.v};
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            whole.push_back(triangle);
        }
    }
    if (whole.empty()) return {};

    constexpr uint32_t kMost = 64;
    std::mt19937 random(seed); // as distribuições da biblioteca padrão variam entre compiladores
    const auto unit = [&] { return static_cast<float>(random() >> 8) / 16777216.0f; };
    std::vector<Vec3> seeds(std::clamp(pieces, 1u, kMost));
    for (Vec3& point : seeds) { // o melhor de alguns: espalha sem alinhar
        float best = -1;
        for (int attempt = 0; attempt < 6; ++attempt) {
            const Vec3 candidate{low.x + (high.x - low.x) * unit(), low.y + (high.y - low.y) * unit(), low.z + (high.z - low.z) * unit()};
            float nearest = kFar;
            for (const Vec3* other = seeds.data(); other != &point; ++other) nearest = std::min(nearest, length(candidate - *other));
            if (nearest > best) best = nearest, point = candidate;
        }
    }

    std::vector<Shard> result;
    std::vector<Edge> cuts;
    std::vector<size_t> order(seeds.size());
    for (const Vec3& own : seeds) {
        std::iota(order.begin(), order.end(), size_t{0});
        std::ranges::sort(order, {}, [&](size_t i) { return length(seeds[i] - own); }); // os vizinhos cortam quase tudo
        std::vector<Triangle> piece = whole;
        for (const size_t i : order) {
            const Vec3 path = seeds[i] - own;
            if (&seeds[i] == &own || length(path) < 1e-5f || piece.empty()) continue;
            const Vec3 normal = normalize(path);
            const Plane plane{normal, dot(normal, (seeds[i] + own) * 0.5f)};
            clip(piece, plane, cuts);
            close(piece, plane, cuts, meshes.size());
        }
        if (piece.empty()) continue;

        Shard shard;
        Vec3 first = piece.front().corners[0].position, last = first, sum;
        for (const Triangle& triangle : piece) {
            const auto& [a, b, c] = triangle.corners;
            const float volume = dot(a.position - own, cross(b.position - own, c.position - own)) / 6;
            shard.volume += volume;
            sum += (a.position + b.position + c.position + own) * (volume * 0.25f);
            for (const Corner& corner : triangle.corners) {
                const Vec3 p = corner.position;
                first = {std::min(first.x, p.x), std::min(first.y, p.y), std::min(first.z, p.z)};
                last = {std::max(last.x, p.x), std::max(last.y, p.y), std::max(last.z, p.z)};
            }
        }
        const Vec3 size = last - first;
        const float box = std::max(size.x, 0.01f) * std::max(size.y, 0.01f) * std::max(size.z, 0.01f);
        if (std::max({size.x, size.y, size.z}) < 1e-3f) continue; // um grão
        const bool solid = shard.volume > box * 0.02f && shard.volume < box * 1.01f; // senão, a malha é aberta
        shard.center = solid ? sum * (1 / shard.volume) : (first + last) * 0.5f;
        if (!solid) shard.volume = box * 0.1f;
        shard.outside.resize(meshes.size());
        for (const Triangle& triangle : piece) {
            MeshData& mesh = triangle.mesh < meshes.size() ? shard.outside[triangle.mesh] : shard.inside;
            for (const Corner& corner : triangle.corners) {
                mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
                const Vec3 n = length(corner.normal) > 1e-6f ? normalize(corner.normal) : Vec3{0, 1, 0};
                mesh.vertices.push_back({corner.position - shard.center, packNormal(n), corner.u, corner.v});
            }
        }
        result.push_back(std::move(shard));
    }
    return result;
}

} // namespace eng
