#include "shapes.h"

#include <engine/terrain/scatter.h>
#include <engine/tiles/boxes.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace eng {
namespace {

constexpr float kMinSize = 0.01f;
constexpr float kMaxSize = 10000;

JPH::ShapeRefC build(const JPH::ShapeSettings& settings) {
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) throw std::runtime_error(std::format("forma inválida: {}", result.GetError().c_str()));
    return result.Get();
}

// A Jolt divide cada quadrado do mesmo modo que TerrainData.
JPH::ShapeRefC groundShape(const TerrainData& terrain) {
    const float corner = -terrain.width() * 0.5f;
    JPH::HeightFieldShapeSettings settings(terrain.heights().data(), JPH::Vec3(corner, 0, corner),
                                           JPH::Vec3(terrain.cell(), 1, terrain.cell()), terrain.points());
    settings.mBitsPerSample = 12;
    return build(settings);
}

// Um cilindro em pé para cada planta, do chão para cima.
JPH::ShapeRefC trunkShapes(const TerrainData& terrain, const ScatterRule& plants, const Body& body) {
    constexpr float kSteps = 16; // tamanhos parecidos usam a mesma forma
    if (!(std::min(body.size.x, body.size.y) >= kMinSize && std::max(body.size.x, body.size.y) <= kMaxSize))
        throw std::runtime_error(std::format("tamanho de colisão fora do intervalo de {} a {}", kMinSize, kMaxSize));
    const uint32_t side = scatterSide(terrain, plants);
    std::vector<PlantSpot> spots;
    scatter(terrain, plants, {0, 0, side, side}, spots);
    if (spots.empty()) return {};
    std::map<int, JPH::ShapeRefC> trunks;
    JPH::StaticCompoundShapeSettings all;
    for (const PlantSpot& spot : spots) {
        const int step = std::max(static_cast<int>(std::lround(spot.size * kSteps)), 1);
        const float size = static_cast<float>(step) / kSteps;
        JPH::ShapeRefC& trunk = trunks[step];
        const float half = body.size.y * size * 0.5f, radius = body.size.x * size * 0.5f;
        if (!trunk) trunk = build(JPH::CylinderShapeSettings(half, radius, std::min({0.05f, half * 0.5f, radius * 0.5f})));
        const Vec3 center = spot.position + rotate(axisAngle({0, 1, 0}, spot.turn), body.offset * size) + Vec3{0, half, 0};
        all.AddShape(toJolt(center), JPH::Quat::sIdentity(), trunk);
    }
    return build(all);
}

// O canto de baixo, à esquerda, fica na origem, e a profundidade, metade para cada lado.
JPH::ShapeRefC tileShapes(const TileMapData& map, Vec3 tile) {
    const float smallest = std::min({tile.x, tile.y, tile.z});
    if (!(smallest >= kMinSize && std::max({tile.x, tile.y, tile.z}) <= kMaxSize))
        throw std::runtime_error(std::format("tamanho dos blocos fora do intervalo de {} a {}", kMinSize, kMaxSize));
    const std::vector<TileBox> boxes = tileBoxes(map);
    if (boxes.empty()) return {};
    const float rounding = std::min(0.02f, smallest * 0.1f);
    const float deep = tile.z * 0.5f;
    JPH::ShapeRefC ramps[2];
    JPH::StaticCompoundShapeSettings all;
    for (const TileBox& box : boxes) {
        const Vec3 corner{static_cast<float>(box.x) * tile.x, static_cast<float>(box.y) * tile.y, 0};
        if (box.kind == TileKind::RampRight || box.kind == TileKind::RampLeft) {
            const bool right = box.kind == TileKind::RampRight;
            JPH::ShapeRefC& ramp = ramps[right ? 0 : 1];
            if (!ramp) {
                const float top = right ? tile.x : 0;
                JPH::Array<JPH::Vec3> points;
                for (const float z : {-deep, deep})
                    for (const JPH::Vec3 point : {JPH::Vec3(0, 0, z), JPH::Vec3(tile.x, 0, z), JPH::Vec3(top, tile.y, z)}) points.push_back(point);
                ramp = build(JPH::ConvexHullShapeSettings(points, rounding));
            }
            all.AddShape(toJolt(corner), JPH::Quat::sIdentity(), ramp);
            continue;
        }
        const Vec3 half{static_cast<float>(box.width) * tile.x * 0.5f, static_cast<float>(box.height) * tile.y * 0.5f, deep};
        JPH::BoxShapeSettings settings(toJolt(half), rounding);
        settings.mUserData = box.kind == TileKind::Platform ? kPlatformShape : 0;
        all.AddShape(toJolt(corner + Vec3{half.x, half.y, 0}), JPH::Quat::sIdentity(), build(settings));
    }
    return build(all);
}

} // namespace

JPH::ShapeRefC Shapes::single(const Body& body, const ShapeOrigin& origin, Vec3 scale) {
    if (onTerrain(body)) {
        if (body.motion != StringId("static")) throw std::runtime_error("terreno e plantas só podem ser \"static\"");
        if (!origin.terrain) throw std::runtime_error(std::format("a forma \"{}\" precisa de um Terrain com arquivo", body.shape.text()));
        return body.shape == StringId("terrain") ? groundShape(*origin.terrain) : trunkShapes(*origin.terrain, origin.plants, body);
    }
    if (body.motion == StringId("dynamic")) throw std::runtime_error("um mapa de blocos não pode ser \"dynamic\"");
    if (!origin.tiles) throw std::runtime_error("a forma \"tiles\" precisa de um Tiles com arquivo");
    return tileShapes(*origin.tiles, origin.tile * scale);
}

void Shapes::prepare(const Body& body, const ShapeOrigin& origin, Vec3 scale) {
    if (body.shape == StringId("model")) {
        meshShape(origin.model, body.motion == StringId("dynamic"));
    } else if (onTerrain(body) || body.shape == StringId("tiles")) {
        constexpr size_t kMost = 64; // o que não chegou a ser usado dá lugar ao novo
        JPH::ShapeRefC shape = single(body, origin, scale);
        const std::scoped_lock lock(mutex_);
        if (prepared_.size() == kMost) prepared_.pop_front();
        prepared_.push_back({body, origin, scale, std::move(shape)});
    }
}

JPH::ShapeRefC Shapes::create(const Body& body, const ShapeOrigin& origin, Vec3 scale) {
    if (onTerrain(body) || body.shape == StringId("tiles")) {
        {
            const std::scoped_lock lock(mutex_);
            const auto ready = std::ranges::find_if(prepared_, [&](const Prepared& one) {
                return one.scale == scale && one.body == body && one.origin == origin;
            });
            if (ready != prepared_.end()) {
                JPH::ShapeRefC shape = std::move(ready->shape);
                prepared_.erase(ready);
                return shape;
            }
        }
        return single(body, origin, scale);
    }
    const Vec3 size = body.size * scale;
    const auto [smallest, largest] = std::minmax({size.x, size.y, size.z});
    if (!(smallest >= kMinSize && largest <= kMaxSize))
        throw std::runtime_error(std::format("tamanho de colisão fora do intervalo de {} a {}", kMinSize, kMaxSize));

    const Vec3 half = size * 0.5f;
    const float radius = std::max(half.x, half.z);
    JPH::ShapeRefC shape;
    if (body.shape == StringId("box")) {
        shape = build(JPH::BoxShapeSettings(toJolt(half), std::min(0.05f, smallest * 0.25f)));
    } else if (body.shape == StringId("sphere")) {
        shape = build(JPH::SphereShapeSettings(largest * 0.5f));
    } else if (body.shape == StringId("cylinder")) {
        shape = build(JPH::CylinderShapeSettings(half.y, radius, std::min(0.05f, smallest * 0.25f)));
    } else if (body.shape == StringId("capsule")) {
        if (half.y > radius + 0.001f) shape = build(JPH::CapsuleShapeSettings(half.y - radius, radius));
        else shape = build(JPH::SphereShapeSettings(radius));
    } else if (body.shape == StringId("model")) {
        shape = meshShape(origin.model, body.motion == StringId("dynamic"));
        shape = build(JPH::ScaledShapeSettings(shape, toJolt(size)));
    } else {
        throw std::runtime_error(std::format("forma de colisão desconhecida \"{}\"", body.shape.text()));
    }
    if (body.offset != Vec3{})
        shape = build(JPH::RotatedTranslatedShapeSettings(toJolt(body.offset * scale), JPH::Quat::sIdentity(), shape));
    return shape;
}

JPH::ShapeRefC Shapes::meshShape(StringId asset, bool convex) {
    const std::pair key{asset.value(), convex};
    {
        const std::scoped_lock lock(mutex_);
        if (const auto known = cache_.find(key); known != cache_.end()) {
            if (!known->second) throw std::runtime_error(std::format("malha de colisão \"{}\" inválida", asset.text()));
            return known->second;
        }
    }
    if (!meshes_ || asset.empty()) throw std::runtime_error("a forma \"model\" precisa de um Model");
    const auto keep = [&](JPH::ShapeRefC shape) { // a outra linha pode ter feito a mesma: vale a primeira
        const std::scoped_lock lock(mutex_);
        return cache_.try_emplace(key, std::move(shape)).first->second;
    };
    try {
        return keep(meshFrom(meshes_(asset), convex));
    } catch (...) {
        keep({});
        throw;
    }
}

JPH::ShapeRefC Shapes::meshFrom(const MeshData& mesh, bool convex) {
    if (convex) { // corpo que se move: envoltória sem reentrâncias
        JPH::Array<JPH::Vec3> points;
        points.reserve(mesh.vertices.size());
        for (const Vertex& vertex : mesh.vertices) points.push_back(toJolt(vertex.position));
        return build(JPH::ConvexHullShapeSettings(points));
    }
    JPH::VertexList vertices;
    vertices.reserve(mesh.vertices.size());
    for (const Vertex& vertex : mesh.vertices)
        vertices.push_back({vertex.position.x, vertex.position.y, vertex.position.z});
    JPH::IndexedTriangleList triangles;
    triangles.reserve(mesh.indices.size() / 3);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
        triangles.push_back({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2], 0});
    return build(JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)));
}

} // namespace eng
