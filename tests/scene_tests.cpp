#include "check.h"

#include <engine/core/file.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene/scene.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace eng;

namespace {

bool near(Vec3 a, Vec3 b) { return length(a - b) < 1e-4f; }

const char* const kScene = R"({
  "version": 1,
  "settings": {"shadowDistance": 50},
  "entities": [
    {"components": {"Name": {"value": "pai"}, "Transform": {"position": [10, 0, 0], "rotation": [0, 90, 0], "scale": [2, 2, 2]}},
     "children": [{"networked": true, "components": {"Transform": {"position": [1, 0, 0]}, "Model": {"color": "#FF8000"}}}]},
    {"networked": true, "components": {"Transform": {}}}
  ]
})";

Registry registry() {
    Registry result;
    registerSceneComponents(result);
    return result;
}

void loading() {
    Scene scene = loadScene(registry(), kScene);
    CHECK(scene.world.size() == 3 && scene.networkedCount == 2 && scene.settings.shadowDistance == 50);
    int found = 0;
    scene.world.each<Model, Networked>([&](Entity entity, const Model& model, const Networked& networked) {
        ++found;
        CHECK(networked.id == 1);
        CHECK((model.color == Color8{255, 128, 0}) && model.asset.text() == "cube");
        const Transform place = worldTransform(scene.world, entity);
        CHECK(near(place.position, {10, 0, -2}) && near(place.scale, {2, 2, 2})); // girado e ampliado pelo pai
    });
    CHECK(found == 1);
}

void roundTrip() {
    const Registry types = registry();
    const Scene first = loadScene(types, kScene);
    const std::string saved = saveScene(types, first.world, first.settings);
    const Scene second = loadScene(types, saved);
    CHECK(saveScene(types, second.world, second.settings) == saved);
    CHECK(second.world.size() == 3 && second.networkedCount == 2);
}

// Um campo binário é hexadecimal nos arquivos, e o que ele não entende é erro.
void binaryFields() {
    const Registry types = registry();
    const auto scene = [](const std::string& parts) { return R"({"version": 1, "entities": [{"components": {"Pose": {"parts": ")" + parts + R"(", "relative": true}}}]})"; };
    const Scene read = loadScene(types, scene("00ff7a"));
    int found = 0;
    const_cast<World&>(read.world).each<const ScriptPose>([&](Entity, const ScriptPose& pose) {
        ++found;
        CHECK(pose.relative && pose.parts.bytes().size() == 3 && std::to_integer<int>(pose.parts.bytes()[1]) == 255);
        ByteWriter out;
        fields::save(out, pose);
        ByteReader in(out.data());
        ScriptPose back;
        fields::load(in, back);
        CHECK(!in.failed() && in.remaining() == 0 && back.parts == pose.parts && back.relative && back.cut == 0);
    });
    CHECK(found == 1 && saveScene(types, read.world, read.settings).find("00ff7a") != std::string::npos);
    for (const char* wrong : {"0", "0g", "FF"}) CHECK(throws<std::runtime_error>([&] { loadScene(types, scene(wrong)); }));
}

void lineEndings() {
    std::string windows;
    for (const char* c = kScene; *c; ++c) {
        if (*c == '\n') windows += '\r';
        windows += *c;
    }
    CHECK(sceneHash(windows) == sceneHash(kScene));
}

void errors() {
    const auto message = [](const std::string& entity) {
        try {
            loadScene(registry(), "{\"version\": 1, \"entities\": [{}, " + entity + "]}");
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    CHECK(message(R"({"components": {"Transform": {"positon": [0, 0, 0]}}})") ==
          "entities[1]: Transform.campo desconhecido \"positon\"");
    CHECK(message(R"({"components": {"Transform": {"position": [0, 0]}}})") ==
          "entities[1]: Transform.position: esperada uma lista de 3 números");
    CHECK(!message(R"({"components": {"Nada": {}}})").empty());
    CHECK(!message(R"({"components": {"Model": {"color": "vermelho"}}})").empty());
    CHECK(!message(R"({"name": "x"})").empty());
    CHECK(throws<std::runtime_error>([] { loadScene(registry(), R"({"version": 2, "entities": []})"); }));
}

void hierarchy() {
    World world;
    const Entity a = world.create(), b = world.create(), c = world.create(), other = world.create();
    setParent(world, b, a);
    setParent(world, c, b);
    CHECK(throws<std::logic_error>([&] { setParent(world, a, c); }));
    setParent(world, c, {}); // solta
    CHECK(!world.has<Parent>(c));
    setParent(world, c, b);
    destroyTree(world, a);
    CHECK(world.size() == 1 && world.alive(other));
}

void schema() {
    Registry a = registry();
    const Registry b = registry();
    CHECK(a.schemaHash() == b.schemaHash());
    a.add<SceneSettings>("Extra");
    CHECK(a.schemaHash() != b.schemaHash());
    CHECK(throws<std::logic_error>([&] { a.add<Name>("Name"); }));
}

const char* const kDoor = R"({"version": 1, "entities": [
  {"networked": true, "components": {"Name": {"value": "porta"}, "Transform": {"scale": [2, 2, 2]}, "Model": {"color": "#FF0000"}, "Light": {}},
   "children": [{"components": {"Name": {"value": "placa"}, "Transform": {"position": [0, 1, 0]}}}]}]})";

std::string message(const auto& action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

std::string sceneOf(const std::string& entity) { return "{\"version\": 1, \"entities\": [" + entity + "]}"; }

void reusableObjects() {
    ObjectLibrary objects;
    objects.set("door.json", kDoor);
    objects.set("wall.json", sceneOf(R"({"components": {"Name": {"value": "parede"}}, "children": [
        {"object": "door.json", "networked": false, "components": {"Light": null, "Model": {"texture": "a.png"}, "Sound": {"volume": 0.5}}}]})"));
    Scene scene = loadScene(registry(), sceneOf(R"({"object": "door.json", "components": {"Transform": {"position": [5, 0, 0]}}}, {"object": "wall.json"})"),
                            objects);
    CHECK(scene.world.size() == 5 && scene.networkedCount == 1);
    int doors = 0;
    scene.world.each<const Name, const Transform, const Model>([&](Entity entity, const Name&, const Transform& transform, const Model& model) {
        ++doors;
        const bool inWall = scene.world.has<Parent>(entity);
        CHECK(near(transform.scale, {2, 2, 2}) && transform.position.x == (inWall ? 0 : 5)); // só a posição muda
        CHECK((model.color == Color8{255, 0, 0}) && model.texture.empty() != inWall);
        CHECK(scene.world.has<Light>(entity) != inWall && scene.world.has<Sound>(entity) == inWall);
        CHECK(scene.world.has<Networked>(entity) != inWall);
        CHECK(treeOf(scene.world, entity).size() == 2);
    });
    CHECK(doors == 2);

    // Erros; a biblioteca fica como estava.
    const uint64_t before = objects.hash();
    CHECK(!message([&] { objects.set("door.json", sceneOf(R"({"object": "wall.json"})")); }).empty()); // um dentro do outro
    CHECK(!message([&] { objects.set("x.json", sceneOf(R"({"object": "nada.json"})")); }).empty());
    CHECK(!message([&] { objects.set("x.json", sceneOf("{}, {}")); }).empty() && !objects.contains("x.json"));
    CHECK(objects.hash() == before && objects.names().size() == 2);
    CHECK(message([&] { loadScene(registry(), sceneOf(R"({}, {"object": "nada.json"})"), objects); }) == "entities[1]: não existe objects/nada.json");
    CHECK(!message([&] { loadScene(registry(), sceneOf(R"({"object": "door.json", "children": []})"), objects); }).empty());
    ObjectLibrary other;
    other.set("door.json", kDoor);
    CHECK(other.hash() != before);
}

void replacing() {
    const Registry types = registry();
    Scene scene = loadScene(types, kScene);
    const Entity person = scene.world.create();
    scene.world.add<Name>(person, {StringId("jogador")});
    std::vector<Entity> old;
    scene.world.eachEntity([&](Entity entity) {
        if (entity != person) old.push_back(entity);
    });
    const std::array keep{person};
    const std::string next = sceneOf(R"({"networked": true, "components": {"Name": {"value": "0"}}}, {"components": {"Name": {"value": "1"}}},
        {"components": {"Name": {"value": "2"}}}, {"components": {"Name": {"value": "3"}}})");
    CHECK(throws<std::runtime_error>([&] { replaceScene(types, sceneOf(R"({}, {"components": {"Nada": {}}})"), {}, scene, keep); }));
    CHECK(scene.world.size() == 4 && scene.world.alive(old[0]) && scene.settings.shadowDistance == 50); // nada mudou
    replaceScene(types, next, {}, scene, keep);
    CHECK(scene.world.size() == 5 && scene.networkedCount == 1 && scene.settings.shadowDistance == SceneSettings{}.shadowDistance);
    CHECK(scene.world.get<Name>(person).value == StringId("jogador"));
    CHECK(std::ranges::none_of(old, [&](Entity entity) { return scene.world.alive(entity); }));
    std::string order; // por índice, como em um mundo novo
    scene.world.eachEntity([&](Entity entity) {
        if (entity != person) order += scene.world.get<Name>(entity).value.text();
    });
    CHECK(order == "0123");
}

} // namespace

int main() {
    reusableObjects();
    replacing();
    loading();
    roundTrip();
    binaryFields();
    lineEndings();
    errors();
    hierarchy();
    schema();
    return testResult();
}
