#include "check.h"

#include <engine/scene/hierarchy.h>
#include <engine/scene_terrain/components.h>
#include <engine/terrain/brush.h>
#include <engine/terrain/data.h>
#include <engine/terrain/file.h>
#include <engine/terrain/generate.h>
#include <engine/terrain/lod.h>
#include <engine/terrain/scatter.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace eng;

namespace {

bool near(float a, float b, float slack = 1e-3f) { return std::abs(a - b) <= slack; }

template <class F>
bool throws(F&& action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

TerrainData hills(uint32_t side = 128, float cell = 1) {
    TerrainData terrain(side, cell);
    raiseHills(terrain, {.height = 20, .size = 40, .clearing = 5, .seed = 3});
    return terrain;
}

void heights() {
    CHECK(throws([] { TerrainData(100, 1); }));
    CHECK(throws([] { TerrainData(4096, 1); }));
    CHECK(throws([] { TerrainData(64, 0); }));
    TerrainData terrain(64, 2);
    CHECK(terrain.width() == 128 && terrain.points() == 65);
    terrain.height(33, 32) = 4; // em (2, 0)
    terrain.changed({33, 32, 34, 33});
    CHECK(near(terrain.heightAt(0, 0), 0) && near(terrain.heightAt(2, 0), 4) && near(terrain.heightAt(1, 0), 2));
    CHECK(near(terrain.heightAt(1, 1), 0));      // na divisa entre os dois triângulos, de (0, 0) a (2, 2)
    CHECK(near(terrain.heightAt(1.5f, 0.5f), 2)); // no triângulo de baixo
    CHECK(near(terrain.heightAt(0.5f, 1.5f), 0));
    CHECK(near(terrain.heightAt(1000, 0), 0));
    CHECK(terrain.contains(64, -64) && !terrain.contains(64.1f, 0));
    CHECK(near(terrain.normal(33, 32).x, 0) && terrain.normal(32, 32).x < -0.5f);
    CHECK(terrain.range(terrain.levels() - 1, 0, 0).high == 4 && terrain.range(0, 2, 2).high == 4 && terrain.range(0, 0, 0).high == 0);
    CHECK(terrain.range(0, 2, 1).high == 4); // o ponto fica na divisa dos blocos
}

void revisions() {
    TerrainData terrain(64, 1);
    const uint64_t start = terrain.revision();
    CHECK(terrain.changedSince(start)->empty());
    terrain.changed({1, 1, 3, 3});
    const uint64_t middle = terrain.revision();
    terrain.changed({10, 10, 12, 12});
    CHECK((*terrain.changedSince(start) == GridRect{1, 1, 12, 12}));
    CHECK((*terrain.changedSince(middle) == GridRect{10, 10, 12, 12}));
    CHECK(!terrain.changedSince(0));
    for (int i = 0; i < 100; ++i) terrain.changed({0, 0, 1, 1});
    CHECK(!terrain.changedSince(start)); // esquecido
    CHECK(TerrainData(64, 1).revision() != terrain.revision());
}

void rays() {
    const TerrainData terrain = hills();
    for (int i = 0; i < 200; ++i) {
        const float x = std::sin(static_cast<float>(i) * 1.7f) * 60, z = std::cos(static_cast<float>(i) * 2.3f) * 60;
        const Vec3 from{x, 60, z};
        const Vec3 path{std::sin(static_cast<float>(i)) * 30, -100, std::cos(static_cast<float>(i) * 0.7f) * 30};
        const auto t = terrain.raycast(from, path);
        const Vec3 end = from + path;
        if (terrain.contains(end.x, end.z)) CHECK(t);
        if (!t) continue;
        const Vec3 point = from + path * *t;
        CHECK(near(point.y, terrain.heightAt(point.x, point.z), 0.02f));
        for (float s = 0; s < *t - 0.01f; s += 0.02f) { // nada antes
            const Vec3 before = from + path * s;
            if (terrain.contains(before.x, before.z)) CHECK(before.y > terrain.heightAt(before.x, before.z) - 0.05f);
        }
    }
    CHECK(near(*terrain.raycast({0, 50, 0}, {0, -100, 0}), (50 - terrain.heightAt(0, 0)) / 100));
    CHECK(!terrain.raycast({0, 50, 0}, {0, 10, 0}) && !terrain.raycast({500, 5, 0}, {10, 0, 0}));
    CHECK(terrain.raycast({-300, 40, 3}, {600, -80, 1})); // de fora para dentro, em diagonal
}

void files() {
    TerrainData terrain = hills(64, 0.5f);
    const std::vector<std::byte> data = writeTerrain(terrain);
    const TerrainData read = readTerrain(data);
    CHECK(read.side() == 64 && read.cell() == 0.5f);
    CHECK(std::ranges::equal(read.heights(), terrain.heights()) && std::ranges::equal(read.ground(), terrain.ground()) &&
          std::ranges::equal(read.plants(), terrain.plants()));
    CHECK(read.range(2, 0, 0).high == terrain.range(2, 0, 0).high);
    for (const size_t size : {size_t{0}, size_t{3}, size_t{15}, size_t{400}, data.size() - 1})
        CHECK(throws([&] { readTerrain(std::span(data).first(size)); }));
    std::vector<std::byte> longer = data;
    longer.push_back({});
    CHECK(throws([&] { readTerrain(longer); }));
    std::vector<std::byte> wrong = data;
    wrong[8] = std::byte{63}; // lado
    CHECK(throws([&] { readTerrain(wrong); }));
    CHECK(writeTerrain(TerrainData(64, 1)).size() < 65 * 65 * 4 + 400); // sem pintura, só as alturas pesam
}

void brushes() {
    TerrainData terrain(64, 1);
    const TerrainPiece before = copyPiece(terrain, terrain.whole());
    const GridRect area = paint(terrain, {.kind = BrushKind::Raise, .radius = 6, .strength = 1}, 0, 0, 0.5f);
    CHECK((area == GridRect{26, 26, 39, 39}));
    CHECK(terrain.heightAt(0, 0) > 3 && terrain.heightAt(4, 0) < terrain.heightAt(2, 0) && terrain.heightAt(7, 0) == 0);
    CHECK(terrain.range(2, 0, 0).high == terrain.heightAt(0, 0));
    const float peak = terrain.heightAt(0, 0);
    paint(terrain, {.kind = BrushKind::Smooth, .radius = 6, .strength = 1}, 0, 0, 0.1f);
    CHECK(terrain.heightAt(0, 0) < peak);
    for (int i = 0; i < 60; ++i) paint(terrain, {.kind = BrushKind::Flatten, .radius = 6, .strength = 1, .level = 2}, 0, 0, 0.05f);
    CHECK(near(terrain.heightAt(0, 0), 2) && near(terrain.heightAt(3, 0), 2, 0.05f));
    paint(terrain, {.kind = BrushKind::Raise, .radius = 6, .strength = 1, .reverse = true}, 0, 0, 1);
    CHECK(terrain.heightAt(0, 0) < 0);
    paint(terrain, {.kind = BrushKind::Roughen, .radius = 10, .strength = 1}, 0, 0, 1);

    for (int i = 0; i < 200; ++i) {
        paint(terrain, {.kind = BrushKind::Ground, .radius = 8, .strength = 0.3f, .channel = static_cast<uint32_t>(i / 20 % 4)}, 3, 3, 1.0f / 60);
        for (const TerrainData::Channels& parts : terrain.ground()) CHECK(parts[0] + parts[1] + parts[2] + parts[3] == 255);
    }
    for (int i = 0; i < 300; ++i) paint(terrain, {.kind = BrushKind::Ground, .radius = 8, .strength = 1, .channel = 2}, 3, 3, 1.0f / 60);
    CHECK(near(terrain.groundAt(3, 3)[2], 1) && terrain.groundAt(20, 20)[0] == 1);

    const Brush sow{.kind = BrushKind::Plant, .radius = 8, .strength = 0.5f, .channel = 1};
    for (int i = 0; i < 300; ++i) paint(terrain, sow, 0, 0, 1.0f / 60);
    CHECK(near(terrain.plantsAt(0, 0)[1], 0.5f, 0.01f) && terrain.plantsAt(0, 0)[0] == 0);
    Brush weed = sow;
    weed.reverse = true;
    for (int i = 0; i < 300; ++i) paint(terrain, weed, 0, 0, 1.0f / 60);
    CHECK(terrain.plantsAt(0, 0)[1] == 0);

    CHECK(paint(terrain, sow, 500, 0, 1).empty()); // fora
    paint(terrain, sow, 32, 32, 1);                // no canto
    pastePiece(terrain, before);
    CHECK(std::ranges::equal(terrain.heights(), before.heights) && std::ranges::equal(terrain.ground(), before.ground) &&
          std::ranges::equal(terrain.plants(), before.plants));
}

void plants() {
    const TerrainData terrain = hills(128, 2);
    const ScatterRule rule{.channel = 1, .spacing = 4, .maxSlope = 25, .sink = 0.1f};
    const uint32_t side = scatterSide(terrain, rule);
    CHECK(side == 64);
    std::vector<PlantSpot> all;
    scatter(terrain, rule, {0, 0, side, side}, all);
    CHECK(all.size() > 50 && all.size() < size_t{side} * side);
    for (const PlantSpot& spot : all) {
        CHECK(terrain.plantsAt(spot.position.x, spot.position.z)[1] > 0);
        CHECK(near(spot.position.y, terrain.heightAt(spot.position.x, spot.position.z) - 0.1f));
        CHECK(terrain.normalAt(spot.position.x, spot.position.z).y >= std::cos(radians(25)) - 1e-4f);
        CHECK(spot.size >= rule.minSize && spot.size <= rule.maxSize);
    }
    std::vector<PlantSpot> parts; // em pedaços, dá no mesmo
    for (uint32_t z = 0; z < side; z += 8)
        for (uint32_t x = 0; x < side; x += 8) scatter(terrain, rule, {x, z, x + 8, z + 8}, parts);
    CHECK(parts.size() == all.size());
    ScatterRule other = rule;
    other.seed = 2;
    std::vector<PlantSpot> moved;
    scatter(terrain, other, {0, 0, side, side}, moved);
    CHECK(moved.size() != all.size() || moved.front().position != all.front().position);
    other.channel = 9;
    moved.clear();
    scatter(terrain, other, {0, 0, side, side}, moved);
    CHECK(moved.empty());
}

// Cada quadrado é coberto uma vez, e onde dois níveis se encontram os pontos do mais fino já deslizaram para os do outro.
void levels() {
    const TerrainData terrain = hills(1024, 1);
    std::vector<TerrainPatch> patches;
    for (const Vec3 eye : {Vec3{0, 2, 0}, Vec3{-300, 30, 217}, Vec3{700, 400, 0}, Vec3{511, 5, -511}}) {
        constexpr float kDetail = 96;
        selectPatches(terrain, eye, kDetail, patches);
        std::vector<int> found(64 * 64, -1);
        size_t blocks = 0;
        for (const TerrainPatch& patch : patches) {
            const uint32_t size = 1u << patch.level;
            for (uint32_t z = 0; z < size; ++z)
                for (uint32_t x = 0; x < size; ++x) {
                    int& level = found[size_t{patch.z / 16 + z} * 64 + patch.x / 16 + x];
                    CHECK(level == -1);
                    level = static_cast<int>(patch.level);
                    ++blocks;
                }
        }
        CHECK(blocks == found.size() && patches.size() < 1200);
        const auto morph = [&](uint32_t x, uint32_t z, int level) {
            const float reach = kDetail * static_cast<float>(1u << level);
            return std::clamp((length(terrain.place(x, z) - eye) / reach - kMorphStart) / (1 - kMorphStart), 0.0f, 1.0f);
        };
        for (uint32_t z = 0; z < 64; ++z)
            for (uint32_t x = 1; x < 64; ++x) {
                const int a = found[size_t{z} * 64 + x - 1], b = found[size_t{z} * 64 + x];
                if (a == b) continue;
                CHECK(std::abs(a - b) == 1);
                for (uint32_t i = 0; i <= 16; ++i) {
                    CHECK(near(morph(x * 16, z * 16 + i, std::min(a, b)), 1));
                    CHECK(near(morph(x * 16, z * 16 + i, std::max(a, b)), 0));
                }
            }
    }
}

void entities() {
    Registry registry;
    registerSceneComponents(registry);
    registerTerrainComponents(registry);
    World world;
    const Entity land = world.create();
    world.add<Transform>(land, {.position = {5, 1, 0}, .scale = {3, 3, 3}});
    world.add<Terrain>(land);
    const Entity trees = world.create();
    world.add<Transform>(trees, {});
    setParent(world, trees, land);
    const Entity other = world.create();
    CHECK(terrainOf(world, trees) == land && terrainOf(world, land) == land && terrainOf(world, other) == Entity{});
    CHECK((terrainOrigin(world, land) == Vec3{5, 1, 0}));

    TerrainData slope(64, 1); // 45 graus à direita do centro
    for (uint32_t z = 0; z < 65; ++z)
        for (uint32_t x = 33; x < 65; ++x) slope.height(x, z) = static_cast<float>(x - 32);
    slope.changed(slope.whole());
    CHECK(near(shownGround({}, slope, -10, 0)[0], 1) && near(shownGround({}, slope, 10, 0)[2], 1));
    CHECK(near(shownGround({.cliff = 0}, slope, 10, 0)[0], 1));
}

} // namespace

int main() {
    heights();
    revisions();
    rays();
    files();
    brushes();
    plants();
    levels();
    entities();
    return testResult();
}
