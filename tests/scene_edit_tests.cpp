#include "check.h"

#include <engine/scene/hierarchy.h>
#include <engine/scene_edit/document.h>
#include <engine/scene_edit/gizmo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eng;

namespace {

bool near(float a, float b) { return std::abs(a - b) < 1e-3f; }
bool near(Vec3 a, Vec3 b) { return length(a - b) < 1e-3f; }

const char* const kScene = R"({
  "version": 1,
  "entities": [
    {"components": {"Name": {"value": "a"}, "Transform": {"position": [1, 0, 0]}, "Model": {}}},
    {"components": {"Name": {"value": "grupo"}, "Transform": {"position": [0, 5, 0], "rotation": [0, 90, 0], "scale": [2, 2, 2]}},
     "children": [
       {"networked": true, "components": {"Name": {"value": "b"}, "Transform": {"position": [1, 0, 0]}}},
       {"components": {"Name": {"value": "c"}, "Transform": {}}}]},
    {"components": {"Name": {"value": "d"}, "Transform": {"position": [0, 0, 9]}}}
  ]
})";

SceneDocument document() {
    Registry registry;
    registerSceneComponents(registry);
    return {std::move(registry), kScene};
}

ObjectId named(const SceneDocument& scene, const std::string& name, ObjectId under = kSceneRoot) {
    for (const ObjectId object : scene.children(under)) {
        if (scene.name(object) == name) return object;
        if (const ObjectId found = named(scene, name, object)) return found;
    }
    return 0;
}

std::string order(const SceneDocument& scene, ObjectId under = kSceneRoot) {
    std::string result;
    for (const ObjectId object : scene.children(under)) {
        result += scene.name(object);
        if (!scene.children(object).empty()) result += "(" + order(scene, object) + ")";
        result += " ";
    }
    return result;
}

Vec3 where(const SceneDocument& scene, ObjectId object) {
    return worldTransform(scene.world(), scene.entity(object)).position;
}

// Toda edição precisa voltar exatamente ao que era e poder ser refeita.
void reversible(const char* what, const std::function<void(SceneDocument&)>& edit) {
    SceneDocument scene = document();
    const std::string before = scene.save();
    edit(scene);
    const std::string after = scene.save();
    const bool changed = before != after && scene.modified() && scene.undoLabel();
    scene.undo();
    const bool undone = scene.save() == before && !scene.modified() && !scene.undoLabel();
    scene.redo();
    const bool redone = scene.save() == after && scene.modified() && !scene.redoLabel();
    scene.undo();
    const bool again = scene.save() == before && scene.objectCount() == 5 && scene.world().size() == 5;
    if (!(changed && undone && redone && again)) std::printf("edição \"%s\" (%d%d%d%d)\n", what, changed, undone, redone, again);
    CHECK(changed && undone && redone && again);
}

void edits() {
    const auto one = [](ObjectId object) { return std::array{object}; };
    reversible("criar", [](SceneDocument& scene) {
        scene.create(named(scene, "grupo"), Json::parse(R"({"components": {"Transform": {}}, "children": [{"components": {}}]})"));
    });
    reversible("duplicar", [&](SceneDocument& scene) {
        CHECK(scene.duplicate(one(named(scene, "grupo"))).size() == 1);
        CHECK(order(scene) == "a grupo(b c ) grupo(b c ) d ");
    });
    reversible("apagar", [](SceneDocument& scene) {
        scene.erase(std::array{named(scene, "a"), named(scene, "grupo"), named(scene, "b")});
        CHECK(order(scene) == "d " && scene.world().size() == 1);
    });
    reversible("campo", [](SceneDocument& scene) {
        const auto both = std::array{named(scene, "a"), named(scene, "b")};
        const ComponentType& transform = *scene.registry().find("Transform");
        scene.setField(both, transform, "scale", fields::toJson(Vec3{3, 3, 3}));
        CHECK(near(scene.world().get<Transform>(scene.entity(both[0])).scale, {3, 3, 3}));
        CHECK(near(scene.world().get<Transform>(scene.entity(both[0])).position, {1, 0, 0})); // o resto não muda
    });
    reversible("componente", [&](SceneDocument& scene) {
        scene.setComponent(one(named(scene, "c")), *scene.registry().find("Sound"), Json::object());
    });
    reversible("remover componente", [&](SceneDocument& scene) {
        scene.setComponent(one(named(scene, "a")), *scene.registry().find("Model"), std::nullopt);
    });
    reversible("rede", [&](SceneDocument& scene) { scene.setNetworked(one(named(scene, "a")), true); });
    reversible("ambiente", [](SceneDocument& scene) {
        SceneSettings settings = scene.settings();
        settings.shadowDistance = 12;
        scene.setSettings(settings);
    });
    reversible("entrar em grupo", [&](SceneDocument& scene) {
        const ObjectId a = named(scene, "a");
        const Vec3 place = where(scene, a);
        scene.move(one(a), named(scene, "grupo"), named(scene, "c"));
        CHECK(order(scene) == "grupo(b a c ) d " && near(where(scene, a), place));
    });
    reversible("sair do grupo", [&](SceneDocument& scene) {
        const ObjectId b = named(scene, "b");
        const Vec3 place = where(scene, b);
        scene.move(one(b), kSceneRoot);
        CHECK(order(scene) == "a grupo(c ) d b " && near(where(scene, b), place));
    });
    reversible("reordenar", [](SceneDocument& scene) {
        scene.move(std::array{named(scene, "d"), named(scene, "a")}, kSceneRoot, named(scene, "grupo"));
        CHECK(order(scene) == "d a grupo(b c ) ");
    });
}

void history() {
    SceneDocument scene = document();
    const ObjectId a = named(scene, "a");
    const auto place = [&](float x) { scene.setTransforms(std::array{std::pair{a, Transform{{x, 0, 0}, {}, {1, 1, 1}}}}); };
    for (int i = 2; i < 50; ++i) place(static_cast<float>(i)); // um arrasto
    scene.endGesture();
    place(100);
    scene.undo();
    CHECK(near(where(scene, a), {49, 0, 0}));
    scene.undo();
    CHECK(near(where(scene, a), {1, 0, 0}) && !scene.undoLabel());

    // O número do objeto sobrevive a apagar e desfazer, com o histórico anterior válido.
    place(7);
    scene.erase(std::array{a});
    CHECK(!scene.exists(a));
    scene.undo();
    CHECK(scene.exists(a) && scene.object(scene.entity(a)) == a && near(where(scene, a), {7, 0, 0}));
    scene.undo();
    CHECK(near(where(scene, a), {1, 0, 0}));

    scene.markSaved();
    place(3);
    CHECK(scene.modified());
    scene.undo();
    CHECK(!scene.modified());
    place(4); // uma edição nova descarta o que foi desfeito
    CHECK(!scene.redoLabel());
}

void refused() {
    SceneDocument scene = document();
    const std::string before = scene.save();
    const std::array both{named(scene, "a"), named(scene, "grupo")};
    CHECK(throws<std::logic_error>([&] { scene.move(both, named(scene, "c")); }));
    CHECK(throws<std::runtime_error>([&] { scene.setField(both, *scene.registry().find("Transform"), "scale", "x"); }));
    CHECK(throws<std::runtime_error>([&] {
        scene.create(kSceneRoot, Json::parse(R"({"components": {}, "children": [{"components": {"Nada": {}}}]})"));
    }));
    CHECK(scene.save() == before && !scene.modified() && !scene.undoLabel());
    scene.move(std::array{named(scene, "a")}, kSceneRoot, named(scene, "grupo")); // já está ali
    CHECK(!scene.undoLabel());
}

void rays() {
    const Transform place{{0, 0, -10}, fromEuler({0, 45, 0}), {2, 4, 2}};
    const Vec3 half{0.5f, 0.5f, 0.5f};
    const auto front = hitBox({{0, 0, 0}, {0, 0, -1}}, place, -half, half);
    CHECK(front && near(*front, 10 - std::sqrt(2.0f))); // quina virada para nós
    CHECK(hitBox({{0, 1.9f, 0}, {0, 0, -1}}, place, -half, half));
    CHECK(!hitBox({{0, 2.1f, 0}, {0, 0, -1}}, place, -half, half));
    CHECK(!hitBox({{0, 0, 0}, {0, 0, 1}}, place, -half, half));
    CHECK(near(distanceToSegment({{0, 3, 5}, {0, 0, -1}}, {-1, 0, 0}, {1, 0, 0}), 3));
    CHECK(near(distanceToSegment({{4, 0, 5}, {0, 0, -1}}, {-1, 0, 0}, {1, 0, 0}), 3));
}

void gizmo() {
    const Vec3 forward{0, 0, -1};
    const GizmoPlace place{{5, 0, 0}, {}, 2};
    const auto at = [](float x, float y) { return Ray{{x, y, 10}, {0, 0, -1}}; }; // projeção paralela
    CHECK(pickHandle(Tool::Move, place, at(6.5f, 0.05f)) == Handle::X);
    CHECK(pickHandle(Tool::Move, place, at(5, 1.5f)) == Handle::Y);
    CHECK(pickHandle(Tool::Move, place, at(5.8f, 0.8f)) == Handle::PlaneZ);
    CHECK(pickHandle(Tool::Move, place, at(5, 0)) == Handle::Center);
    CHECK(pickHandle(Tool::Move, place, at(9, 9)) == Handle::None);
    CHECK(pickHandle(Tool::Rotate, place, at(5 + std::sqrt(2.0f), std::sqrt(2.0f))) == Handle::Z);

    const Transform start{{5, 0, 0}, {}, {1, 2, 3}};
    GizmoDrag move(Tool::Move, Handle::X, place, at(6, 0), forward);
    CHECK(near(move.apply(start, move.update(at(8.2f, 3))).position, {7.2f, 0, 0})); // só no eixo
    CHECK(near(move.apply(start, move.update(at(8.2f, 3), 0.5f)).position, {7, 0, 0}));
    GizmoDrag turn(Tool::Rotate, Handle::Z, place, at(7, 0), forward);
    const Transform turned = turn.apply({{6, 0, 0}, {}, {1, 1, 1}}, turn.update(at(5, 2)));
    CHECK(near(turned.position, {5, 1, 0}) && near(rotate(turned.rotation, {1, 0, 0}), {0, 1, 0}));
    GizmoDrag grow(Tool::Scale, Handle::Y, place, at(5, 2), forward);
    CHECK(near(grow.apply(start, grow.update(at(5, 4))).scale, {1, 4, 3}));
    GizmoDrag all(Tool::Scale, Handle::Center, place, at(5, 0), forward);
    CHECK(near(all.apply(start, all.update(at(6, 1))).scale, {2, 4, 6}));
}

const char* const kPost = R"({"version": 1, "entities": [
  {"components": {"Name": {"value": "poste"}, "Transform": {"scale": [2, 2, 2]}, "Model": {"color": "#FF0000"}, "Light": {"range": 5}},
   "children": [{"components": {"Name": {"value": "placa"}, "Transform": {"position": [0, 1, 0]}}}]}]})";

void copies() {
    ObjectLibrary objects;
    objects.set("post.json", kPost);
    Registry registry;
    registerSceneComponents(registry);
    SceneDocument scene(std::move(registry), kScene, objects);
    const std::string original = scene.save();

    // A cópia é um objeto só; o arquivo guarda o que ela tem de diferente.
    const ObjectId post = scene.create(kSceneRoot, Json::parse(R"({"object": "post.json", "components": {"Transform": {"position": [3, 0, 0]}}})"));
    CHECK(scene.objectCount() == 6 && scene.world().size() == 7 && scene.children(post).empty() && scene.original(post) == "post.json");
    const auto saved = [&](ObjectId object) {
        const Json root = Json::parse(scene.save());
        const auto& roots = scene.children(kSceneRoot);
        return sceneEntities(root).at(static_cast<size_t>(std::ranges::find(roots, object) - roots.begin()));
    };
    CHECK(saved(post) == Json::parse(R"({"object": "post.json", "components": {"Transform": {"position": [3, 0, 0]}}})"));
    size_t mine = 0;
    scene.world().each<const Name>([&](Entity entity, const Name& name) {
        if (name.value == StringId("placa")) mine += scene.object(entity) == post; // clicar nela escolhe a cópia
    });
    CHECK(mine == 1);

    const ComponentType& light = *scene.registry().find("Light");
    const ComponentType& model = *scene.registry().find("Model");
    CHECK(!scene.differs(post, light) && !scene.differs(post, model));
    scene.setField(std::array{post}, light, "range", 9.0);
    scene.setComponent(std::array{post}, model, std::nullopt);
    scene.setNetworked(std::array{post}, true);
    CHECK(scene.differs(post, light) && scene.differs(post, model));
    CHECK(saved(post) == Json::parse(R"({"object": "post.json", "networked": true, "components":
        {"Transform": {"position": [3, 0, 0]}, "Model": null, "Light": {"range": 9}}})"));

    // O que foi salvo abre igual.
    Registry again;
    registerSceneComponents(again);
    CHECK(SceneDocument(std::move(again), scene.save(), objects).save() == scene.save());

    scene.revert(std::array{post}, model);
    scene.revert(std::array{post}, light);
    CHECK(!scene.differs(post, light) && scene.world().get<Light>(scene.entity(post)).range == 5);
    CHECK((scene.world().get<Model>(scene.entity(post)).color == Color8{255, 0, 0}));
    scene.undo();
    CHECK(scene.world().get<Light>(scene.entity(post)).range == 9);

    const std::vector<ObjectId> twin = scene.duplicate(std::array{post});
    CHECK(twin.size() == 1 && scene.original(twin[0]) == "post.json" && saved(twin[0]) == saved(post));
    CHECK(throws<std::logic_error>([&] { scene.move(std::array{named(scene, "a")}, post); }));
    CHECK(throws<std::logic_error>([&] { scene.create(post, Json::object()); }));

    scene.unlink(std::array{post});
    CHECK(scene.original(post).empty() && scene.children(post).size() == 1 && scene.world().get<Light>(scene.entity(post)).range == 9);
    scene.undo();
    CHECK(scene.original(post) == "post.json" && scene.children(post).empty());
    while (scene.undoLabel()) scene.undo();
    CHECK(scene.save() == original && scene.world().size() == 5);
    while (scene.redoLabel()) scene.redo();
    CHECK(scene.children(post).size() == 1);
}

void becomingReusable() {
    SceneDocument scene = document();
    const std::string before = scene.save();
    const ObjectId group = named(scene, "grupo");
    const Transform place = scene.world().get<Transform>(scene.entity(group));
    const std::string text = scene.originalText(group);
    scene.link(group, "group.json", text);
    CHECK(scene.original(group) == "group.json" && scene.world().size() == 5 && scene.objectCount() == 3);
    CHECK(scene.world().get<Transform>(scene.entity(group)) == place);
    CHECK(near(scene.objects().original("group.json").at("components").at("Transform").at("position").at(size_t{1}).real(), 0));
    const std::string after = scene.save();
    CHECK(after.find("group.json") != std::string::npos && after.find("\"b\"") == std::string::npos);
    scene.undo();
    CHECK(scene.save() == before && scene.children(group).size() == 2);
    scene.redo();
    CHECK(scene.save() == after);

    // Uma variação: o original novo é uma cópia do primeiro.
    scene.setNetworked(std::array{group}, true);
    scene.link(group, "variation.json", scene.originalText(group));
    CHECK(scene.original(group) == "variation.json" && scene.world().has<Networked>(scene.entity(group)) && scene.world().size() == 5);
    CHECK(throws<std::runtime_error>([&] { scene.link(group, "group.json", scene.originalText(group)); })); // conteria ele mesmo
}

} // namespace

int main() {
    copies();
    becomingReusable();
    edits();
    history();
    refused();
    rays();
    gizmo();
    return testResult();
}
