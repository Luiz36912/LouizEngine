#include "check.h"

#include <engine/core/file.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_2d/sprite_player.h>
#include <engine/tiles/boxes.h>
#include <engine/tiles/file.h>
#include <engine/tiles/library.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace eng;

namespace {

constexpr float kStep = 1.0f / 60;

template <class F>
bool fails(F&& action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void data() {
    TileMapData map(4, 3, "tiles.png", 8, 2);
    CHECK(map.tiles() == 16 && map.tile(0, 0) == 0 && map.kind(0, 0) == TileKind::Air);
    const uint64_t before = map.revision();
    map.setTile(1, 2, 5);
    CHECK(map.revision() != before && map.tile(1, 2) == 5 && map.kind(1, 2) == TileKind::Solid);
    const uint64_t after = map.revision();
    map.setTile(1, 2, 5);
    map.setTile(-1, 0, 5);
    map.setTile(4, 0, 5);
    map.setTile(0, 0, 17); // não existe
    CHECK(map.revision() == after && map.tile(-1, 0) == 0 && map.tile(0, 0) == 0);
    map.setKind(5, TileKind::Platform);
    CHECK(map.kind(1, 2) == TileKind::Platform && map.kindOf(6) == TileKind::Solid);

    map.resize(2, 5);
    CHECK(map.tile(1, 2) == 5 && map.width() == 2 && map.height() == 5);
    map.resize(6, 3);
    CHECK(map.tile(1, 2) == 5 && std::ranges::count(map.cells(), uint16_t{0}) == 17);
    map.setTile(0, 0, 16);
    map.setImage("outra.png", 4, 2);
    CHECK(map.tile(0, 0) == 0 && map.tile(1, 2) == 5 && map.kind(1, 2) == TileKind::Platform);
    CHECK(fails([] { TileMapData(0, 3, "", 1, 1); }));
    CHECK(fails([] { TileMapData(3, 3, "", 100, 100); }));
    CHECK(fails([&] { map.resize(5000, 2); }));
}

void file() {
    TileMapData map(3, 2, "tiles/grass.png", 4, 2);
    map.setTile(0, 0, 1);
    map.setTile(2, 1, 8);
    map.setKind(2, TileKind::Air);
    map.setKind(3, TileKind::Platform);
    map.setKind(4, TileKind::RampRight);
    map.setKind(5, TileKind::RampLeft);
    const std::string text = writeTiles(map);
    CHECK(text.find("\"0 0 8\"") < text.find("\"1 0 0\"")); // a fileira de cima vem primeiro
    const TileMapData read = readTiles(text);
    CHECK(std::ranges::equal(read.cells(), map.cells()) && read.image() == "tiles/grass.png" && read.columns() == 4);
    for (uint16_t tile = 0; tile <= 8; ++tile) CHECK(read.kindOf(tile) == map.kindOf(tile));
    CHECK(writeTiles(read) == text);

    const auto broken = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        changed.replace(changed.find(from), from.size(), to);
        return fails([&] { readTiles(changed); });
    };
    CHECK(broken("\"0 0 8\"", "\"0 0 9\""));
    CHECK(broken("\"0 0 8\"", "\"0 0\""));
    CHECK(broken("\"0 0 8\"", "\"0 0 8 1\""));
    CHECK(broken("\"0 0 8\"", "\"0 -1 8\""));
    CHECK(broken("\"height\": 2", "\"height\": 3"));
    CHECK(broken("\"version\": 1", "\"version\": 2"));
    CHECK(broken("\"rows\": 2", "\"rows\": 0"));

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "engine-tiles-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "maps");
    writeTextFile(folder / "maps" / "one.tiles", text);
    TilesLibrary library(folder);
    CHECK(library.find("maps/one.tiles") && !library.find("maps/two.tiles"));
    const uint64_t hash = library.hash();
    auto other = std::make_shared<TileMapData>(read);
    library.set("maps/one.tiles", other);
    CHECK(library.hash() == hash); // mesmo conteúdo
    other->setTile(1, 1, 2);
    library.set("maps/one.tiles", other);
    CHECK(library.hash() != hash);
    writeTextFile(folder / "maps" / "one.tiles", "{}");
    CHECK(fails([&] { TilesLibrary{folder}; }));
    std::filesystem::remove_all(folder);
}

void boxes() {
    TileMapData map(40, 30, "", 5, 1);
    map.setKind(2, TileKind::Platform);
    map.setKind(3, TileKind::RampRight);
    map.setKind(4, TileKind::RampLeft);
    map.setKind(5, TileKind::Air);
    CHECK(tileBoxes(map).empty());
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40; ++x) map.setTile(x, y, 1);
    const std::vector<TileBox> whole{{.x = 0, .y = 0, .width = 40, .height = 30}};
    CHECK(tileBoxes(map) == whole);

    // Sorteado: cada casa que barra fica em exatamente uma peça, e do tipo certo.
    uint32_t random = 7;
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40; ++x) {
            random = random * 1664525 + 1013904223;
            map.setTile(x, y, (random >> 16) % 3 == 0 ? static_cast<uint16_t>((random >> 20) % 6) : uint16_t{1});
        }
    std::vector<int> covered(40 * 30, 0);
    const std::vector<TileBox> found = tileBoxes(map);
    for (const TileBox& box : found) {
        if (box.kind == TileKind::RampRight || box.kind == TileKind::RampLeft) CHECK(box.width == 1 && box.height == 1);
        if (box.kind == TileKind::Platform) CHECK(box.height == 1);
        for (uint32_t y = box.y; y < box.y + box.height; ++y)
            for (uint32_t x = box.x; x < box.x + box.width; ++x) {
                ++covered[y * 40 + x];
                CHECK(map.kind(static_cast<int>(x), static_cast<int>(y)) == box.kind);
            }
    }
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40; ++x) CHECK(covered[static_cast<size_t>(y * 40 + x)] == (map.kind(x, y) == TileKind::Air ? 0 : 1));
    CHECK(found.size() < 700);
}

// Uma fase: chão de 0 a 20, parede na ponta direita, uma plataforma a 3 de altura, uma rampa e um degrau.
struct Level {
    std::shared_ptr<TileMapData> map = std::make_shared<TileMapData>(20, 12, "", 4, 1);
    World world;
    TilesSource source = [this](StringId asset) { return asset == StringId("fase.tiles") ? map : nullptr; };
    PhysicsWorld physics{world, PhysicsWorld::Mode::Simulate, {}, {}, source};
    Entity tiles = world.create();
    Entity self = world.create();
    CharacterState state;
    CharacterShape shape{0.4f, 1.6f};

    Level() {
        map->setKind(2, TileKind::Platform);
        map->setKind(3, TileKind::RampRight);
        for (int x = 0; x < 20; ++x) map->setTile(x, 0, 1);
        for (int y = 1; y < 12; ++y) map->setTile(19, y, 1);
        for (int x = 4; x < 8; ++x) map->setTile(x, 3, 2);
        map->setTile(12, 1, 3);
        map->setTile(13, 1, 1);
        world.add<Transform>(tiles, {.position = {-5, 2, 1}});
        world.add<Tiles>(tiles).asset = StringId("fase.tiles");
        world.add<Body>(tiles).shape = StringId("tiles");
        world.add<Transform>(self, {});
        physics.step(kStep);
    }
    // Posição dos pés em casas do mapa.
    void put(float x, float y) { state = {.position = {x - 5, y + 2 + shape.height / 2, 1}, .velocity = {}, .grounded = false, .ride = {}}; }
    float x() const { return state.position.x + 5; }
    float feet() const { return state.position.y - shape.height / 2 - 2; }
    void walk(float speed, int steps, float jump = 0) {
        for (int i = 0; i < steps; ++i) state = physics.moveCharacter(self, shape, state, {{speed, 0, 0}, jump, false}, kStep);
    }
};

void character() {
    Level level;
    CHECK(level.physics.bodyCount() == 1);
    level.put(2, 3);
    level.walk(0, 60);
    CHECK(level.state.grounded && std::abs(level.feet() - 1) < 0.05f);

    // Pula de baixo, atravessa a plataforma e fica em cima.
    level.put(6, 1);
    level.walk(0, 5);
    level.walk(0, 1, 13);
    float top = 0;
    for (int i = 0; i < 90; ++i) {
        level.walk(0, 1);
        top = std::max(top, level.feet());
    }
    CHECK(top > 4.1f && std::abs(level.feet() - 4) < 0.05f && level.state.grounded);
    level.walk(5, 58); // sai pela ponta e cai no chão
    CHECK(level.x() > 8 && std::abs(level.feet() - 1) < 0.05f);

    // Passa andando por baixo dela.
    level.put(3, 1);
    level.walk(5, 72);
    CHECK(level.x() > 8.5f && std::abs(level.feet() - 1) < 0.05f);

    // Sobe a rampa até o bloco de cima e, no fim, a parede barra.
    level.put(10, 1);
    level.walk(4, 75); // de subida, vai mais devagar
    CHECK(level.x() > 12.7f && std::abs(level.feet() - 2) < 0.1f);
    level.walk(8, 120);
    CHECK(level.x() < 18.7f && level.x() > 18.4f && std::abs(level.state.position.z - 1) < 0.01f);

    // Apagar um bloco abre um buraco.
    level.put(2.5f, 1);
    level.walk(0, 10);
    for (int x = 1; x < 4; ++x) level.map->setTile(x, 0, 0);
    level.physics.step(kStep);
    level.walk(0, 60);
    CHECK(level.feet() < 0);
}

void bodies() {
    Level level;
    const auto drop = [&](float x, float y, StringId shape, Vec3 velocity) {
        const Entity entity = level.world.create();
        level.world.add<Transform>(entity, {.position = {x - 5, y + 2, 1}});
        level.world.add<Body>(entity, {.motion = StringId("dynamic"), .shape = shape, .size = {0.8f, 0.8f, 0.8f}, .flat = true});
        level.physics.setVelocity(entity, velocity);
        return entity;
    };
    const Entity box = drop(6, 6, StringId("box"), {0, -20, 0}); // rápido: não atravessa a plataforma
    const Entity rising = drop(5, 1.5f, StringId("box"), {0, 15, 0});
    const Entity ball = drop(9, 1.5f, StringId("sphere"), {-6, 0, 3});
    const Entity tilted = drop(16, 3, StringId("box"), {});
    level.world.get<Transform>(tilted).rotation = axisAngle({0, 0, 1}, 0.6f);
    float highest = 0;
    for (int i = 0; i < 240; ++i) {
        level.physics.step(kStep);
        highest = std::max(highest, level.world.get<Transform>(rising).position.y - 2);
        for (const Entity entity : {box, rising, ball, tilted}) {
            const Transform& at = level.world.get<Transform>(entity);
            CHECK(std::abs(at.position.z - 1) < 0.001f && std::abs(at.rotation.x) < 0.001f && std::abs(at.rotation.y) < 0.001f);
        }
    }
    const auto height = [&](Entity entity) { return level.world.get<Transform>(entity).position.y - 2; };
    CHECK(std::abs(height(box) - 4.4f) < 0.05f);
    CHECK(highest > 5 && std::abs(height(rising) - 4.4f) < 0.05f);
    CHECK(std::abs(height(tilted) - 1.4f) < 0.05f);
    CHECK(level.world.get<Transform>(ball).position.x + 5 < 8);
}

void spots() {
    Level level;
    const auto at = [&](float x, float y) { return tileAt(level.world, level.source, {x - 5, y + 2, 8}); };
    CHECK(at(0.5f, 0.5f) && at(0.5f, 0.5f)->tile == 1 && at(0.5f, 0.5f)->entity == level.tiles);
    CHECK(at(5.5f, 3.9f)->kind == TileKind::Platform && at(5.5f, 3.9f)->x == 5 && at(5.5f, 3.9f)->y == 3);
    CHECK(!at(5.5f, 4.1f) && !at(-0.1f, 0.5f) && !at(20.1f, 0.5f) && !at(1e30f, 0));
    CHECK(at(12.5f, 1.5f)->kind == TileKind::RampRight);

    // Um enfeite na frente não esconde o que barra.
    auto decor = std::make_shared<TileMapData>(20, 12, "", 1, 1);
    decor->setKind(1, TileKind::Air);
    decor->setTile(0, 0, 1);
    decor->setTile(0, 5, 1);
    const Entity front = level.world.create();
    level.world.add<Transform>(front, {.position = {-5, 2, 1}});
    level.world.add<Tiles>(front, {.asset = StringId("enfeite.tiles"), .layer = 5});
    const TilesSource both = [&](StringId asset) -> TilesPtr { return asset == StringId("enfeite.tiles") ? decor : level.map; };
    CHECK(tileAt(level.world, both, {-4.5f, 2.5f, 0})->entity == level.tiles);
    CHECK(tileAt(level.world, both, {-4.5f, 7.5f, 0})->entity == front);

    Transform& place = level.world.get<Transform>(level.tiles);
    place.scale = {2, 2, 1};
    place.rotation = axisAngle({0, 0, 1}, std::numbers::pi_v<float> / 2);
    CHECK(tileAt(level.world, level.source, place.position + Vec3{-1, 5, 0})->x == 2);
}

void frames() {
    CHECK(frameAt(3, 4, 10, true, 0) == 3 && frameAt(3, 4, 10, true, 0.35f) == 6 && frameAt(3, 4, 10, true, 0.45f) == 3);
    CHECK(frameAt(3, 4, 10, false, 5) == 6 && frameAt(3, 1, 10, true, 5) == 3 && frameAt(3, 4, 0, true, 5) == 3);

    constexpr Vec3 kRight{1, 0, 0};
    World world;
    SpritePlayer player;
    const Entity coin = world.create();
    world.add<Transform>(coin, {});
    world.add<Sprite>(coin, {.columns = 4, .rows = 2, .frame = 2, .frames = 3, .speed = 10, .loop = false});
    const auto shown = [&](Entity entity, Vec3 up = {0, 1, 0}) { return player.look(world, entity, world.get<Sprite>(entity), kRight, up); };
    player.update(world, 0.1f);
    CHECK(shown(coin).frame == 1);
    for (int i = 0; i < 10; ++i) player.update(world, 0.1f);
    CHECK(shown(coin).frame == 3); // parou no último
    ++world.get<Sprite>(coin).times;
    player.update(world, 0.1f);
    CHECK(shown(coin).frame == 1);

    const Entity hero = world.create();
    world.add<Transform>(hero, {.rotation = axisAngle({0, 1, 0}, std::numbers::pi_v<float> / 2)}); // para -X
    world.add<Sprite>(hero, {.columns = 4, .rows = 4, .speed = 10});
    world.add<SpriteGait>(hero, {.idle = 1, .walk = 5, .walkFrames = 4, .jump = 9, .fall = 10, .action = 13, .actionFrames = 2});
    world.add<Moving>(hero, {.speed = 0, .grounded = true});
    player.update(world, 0.02f);
    CHECK(shown(hero).frame == 0 && shown(hero).flip);
    world.get<Moving>(hero).speed = 5;
    world.get<Transform>(hero).rotation = axisAngle({0, 1, 0}, -std::numbers::pi_v<float> / 2);
    for (int i = 0; i < 8; ++i) player.update(world, 0.02f);
    CHECK(shown(hero).frame == 5 && !shown(hero).flip);
    world.get<Moving>(hero).grounded = false;
    for (int i = 0; i < 10; ++i) {
        world.get<Transform>(hero).position.y += 0.1f;
        player.update(world, 0.02f);
    }
    CHECK(shown(hero).frame == 8);
    for (int i = 0; i < 20; ++i) {
        world.get<Transform>(hero).position.y -= 0.1f;
        player.update(world, 0.02f);
    }
    CHECK(shown(hero).frame == 9);
    ++world.get<SpriteGait>(hero).times;
    player.update(world, 0.02f);
    CHECK(shown(hero).frame == 12);
    for (int i = 0; i < 6; ++i) player.update(world, 0.02f);
    CHECK(shown(hero).frame == 13);
    for (int i = 0; i < 10; ++i) player.update(world, 0.02f);
    CHECK(shown(hero).frame != 13 && shown(hero).frame != 12);

    // Visto de cima, para o fundo da tela (-Z) e para o lado.
    world.get<SpriteGait>(hero) = {.idle = 1, .walk = 1, .walkFrames = 1, .fourWays = true};
    world.get<Moving>(hero) = {.speed = 5, .grounded = true};
    world.get<Transform>(hero).rotation = {};
    player.update(world, 0.02f);
    CHECK(shown(hero, {0, 0, -1}).frame == 4);
    world.get<Transform>(hero).rotation = axisAngle({0, 1, 0}, std::numbers::pi_v<float>);
    player.update(world, 0.02f);
    CHECK(shown(hero, {0, 0, -1}).frame == 0);
    world.get<Transform>(hero).rotation = axisAngle({0, 1, 0}, std::numbers::pi_v<float> / 2);
    player.update(world, 0.02f);
    CHECK(shown(hero, {0, 0, -1}).frame == 8 && shown(hero, {0, 0, -1}).flip);

    // Sem Moving, o movimento sai da mudança de lugar.
    const Entity foe = world.create();
    world.add<Transform>(foe, {});
    world.add<Sprite>(foe, {.columns = 4, .rows = 1});
    world.add<SpriteGait>(foe, {.idle = 1, .walk = 3});
    player.update(world, 0.02f);
    CHECK(shown(foe).frame == 0);
    for (int i = 0; i < 20; ++i) {
        world.get<Transform>(foe).position.x -= 0.05f;
        player.update(world, 0.02f);
    }
    CHECK(shown(foe).frame == 2 && shown(foe).flip);
}

} // namespace

int main() {
    data();
    file();
    boxes();
    character();
    bodies();
    spots();
    frames();
    return testResult();
}
