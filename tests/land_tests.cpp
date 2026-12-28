#include "check.h"

#include <engine/physics/physics_world.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_navigation/walkers.h>
#include <engine/scene_terrain/components.h>
#include <engine/terrain/brush.h>
#include <engine/terrain/generate.h>
#include <engine/terrain/scatter.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;
constexpr Vec3 kOrigin{30, 5, -10};

// Um terreno com morros, fora da origem, e árvores.
struct Land {
    std::shared_ptr<TerrainData> data = std::make_shared<TerrainData>(128, 1.5f);
    World world;
    PhysicsWorld physics{world, PhysicsWorld::Mode::Simulate, {},
                         [this](StringId asset) { return asset == StringId("morros.terrain") ? data : nullptr; }};
    Entity ground = world.create();
    Entity trees = world.create();

    explicit Land(float height = 15) {
        raiseHills(*data, {.height = height, .size = 50, .clearing = 5, .seed = 4});
        world.add<Transform>(ground, {.position = kOrigin});
        world.add<Terrain>(ground).asset = StringId("morros.terrain");
        world.add<Body>(ground).shape = StringId("terrain");
        world.add<Transform>(trees, {});
        setParent(world, trees, ground);
        world.add<Plants>(trees, {.spacing = 6});
        world.add<Body>(trees, {.shape = StringId("plants"), .size = {0.6f, 4, 0.6f}});
        physics.step(kStep);
    }
    float height(Vec3 at) const { return data->heightAt(at.x - kOrigin.x, at.z - kOrigin.z) + kOrigin.y; }
    Entity block(Vec3 position, Vec3 size) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position});
        world.add<Body>(entity, {.motion = StringId("dynamic"), .size = size});
        return entity;
    }
};

void shapes() {
    Land land;
    CHECK(land.physics.bodyCount() == 2);
    int onGround = 0;
    for (int i = 0; i < 400; ++i) {
        const Vec3 from = kOrigin + Vec3{std::sin(static_cast<float>(i) * 1.3f) * 90, 80, std::cos(static_cast<float>(i) * 0.9f) * 90};
        const auto hit = land.physics.raycast(from, {0, -200, 0});
        CHECK(hit);
        if (!hit || hit->entity != land.ground) continue;
        ++onGround;
        CHECK(std::abs(hit->position.y - land.height(from)) < 0.03f);
        CHECK(hit->normal.y > 0);
    }
    CHECK(onGround > 300);

    std::vector<PlantSpot> spots;
    const uint32_t side = scatterSide(*land.data, scatterRule(land.world.get<Plants>(land.trees)));
    scatter(*land.data, scatterRule(land.world.get<Plants>(land.trees)), {0, 0, side, side}, spots);
    CHECK(!spots.empty());
    for (const PlantSpot& spot : spots) {
        const auto hit = land.physics.raycast(kOrigin + spot.position + Vec3{0, 50, 0}, {0, -100, 0});
        CHECK(hit && hit->entity == land.trees && std::abs(hit->position.y - (kOrigin.y + spot.position.y + 4 * spot.size)) < 0.2f);
    }

    // Mudou o terreno: a colisão acompanha.
    paint(*land.data, {.kind = BrushKind::Raise, .radius = 10, .strength = 1}, 0, 0, 1);
    land.physics.step(kStep);
    const auto hill = land.physics.raycast(kOrigin + Vec3{0, 80, 0}, {0, -200, 0});
    CHECK(hill && std::abs(hill->position.y - land.height(kOrigin)) < 0.03f && hill->position.y > kOrigin.y + 5);
    land.world.get<Plants>(land.trees).channel = 4; // nada pintado: nenhuma árvore, e sem erro
    land.physics.step(kStep);
    CHECK(land.physics.bodyCount() == 1);
    land.world.get<Terrain>(land.ground).asset = StringId("outro.terrain");
    land.physics.step(kStep);
    CHECK(land.physics.bodyCount() == 0);
}

void moving() {
    Land land;
    land.world.destroy(land.trees);
    std::vector<Entity> boxes;
    for (int i = 0; i < 20; ++i) {
        const Vec3 at = kOrigin + Vec3{std::sin(static_cast<float>(i) * 2) * 60, 0, std::cos(static_cast<float>(i) * 3) * 60};
        boxes.push_back(land.block({at.x, land.height(at) + 1.5f, at.z}, {1, 1, 1}));
    }
    for (int i = 0; i < 600; ++i) land.physics.step(kStep);
    for (const Entity box : boxes) {
        const Vec3 at = land.world.get<Transform>(box).position;
        CHECK(at.y > land.height(at) - 0.05f && at.y < land.height(at) + 1.2f); // nem afunda nem flutua
    }

    // Uma pessoa anda por morros e vales com os pés no chão.
    const Entity person = land.world.create();
    CharacterState state{.position = kOrigin + Vec3{0, 3, 0}};
    const CharacterShape shape{0.4f, 1.8f};
    int airborne = 0;
    for (int i = 0; i < 900; ++i) {
        const Vec3 walk{std::cos(static_cast<float>(i) * 0.01f) * 6, 0, std::sin(static_cast<float>(i) * 0.013f) * 6};
        state = land.physics.moveCharacter(person, shape, state, {.walk = walk}, kStep);
        const float feet = state.position.y - 0.9f - land.height(state.position);
        CHECK(feet > -0.06f);
        if (i > 60) airborne += !state.grounded;
    }
    if (airborne > 20) std::printf("no ar: %d\n", airborne);
    CHECK(airborne <= 20);

    // E um veículo sobe um morro.
    for (const Entity box : boxes) land.world.destroy(box);
    const Entity car = land.world.create();
    const Vec3 start = kOrigin + Vec3{0, 1.5f, 0};
    land.world.add<Transform>(car, {.position = start});
    land.world.add<Vehicle>(car);
    land.world.add<Body>(car, {.motion = StringId("dynamic"), .size = {1.8f, 0.8f, 4}, .mass = 1200});
    for (const Vec3 at : {Vec3{-0.9f, -0.35f, -1.3f}, {0.9f, -0.35f, -1.3f}, {-0.9f, -0.35f, 1.3f}, {0.9f, -0.35f, 1.3f}}) {
        const Entity wheel = land.world.create();
        land.world.add<Transform>(wheel, {.position = at, .scale = {0.25f, 0.56f, 0.56f}});
        land.world.add<Wheel>(wheel).drive = true;
        setParent(land.world, wheel, car);
    }
    land.physics.step(kStep);
    float farthest = 0;
    for (int i = 0; i < 360; ++i) {
        land.physics.drive(car, {1, 0, false, false});
        land.physics.step(kStep);
        const Vec3 at = land.world.get<Transform>(car).position;
        if (land.data->contains(at.x - kOrigin.x, at.z - kOrigin.z)) CHECK(at.y > land.height(at));
        farthest = std::max(farthest, length((at - start) * Vec3{1, 0, 1}));
    }
    if (farthest <= 25) std::printf("carro: %.1f\n", static_cast<double>(farthest));
    CHECK(farthest > 25);
}

void paths() {
    Land land(8);
    Walkers walkers(land.world, land.physics);
    const auto at = [&](float x, float z) {
        const Vec3 place = kOrigin + Vec3{x, 0, z};
        return Vec3{place.x, land.height(place), place.z};
    };
    const Path path = walkers.findPath(at(-60, -50), at(60, 55), {});
    CHECK(path.complete && path.points.size() > 1);
    // Não atravessa nenhuma árvore.
    std::vector<PlantSpot> spots;
    const uint32_t side = scatterSide(*land.data, scatterRule(land.world.get<Plants>(land.trees)));
    scatter(*land.data, scatterRule(land.world.get<Plants>(land.trees)), {0, 0, side, side}, spots);
    Vec3 from = at(-60, -50);
    for (const Vec3 to : path.points) {
        for (float t = 0; t <= 1; t += 0.01f) {
            const Vec3 point = blend(from, to, t) - kOrigin;
            for (const PlantSpot& spot : spots) CHECK(std::hypot(point.x - spot.position.x, point.z - spot.position.z) > 0.4f);
        }
        from = to;
    }
}

} // namespace

int main() {
    shapes();
    moving();
    paths();
    return testResult();
}
