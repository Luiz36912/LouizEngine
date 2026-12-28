#include "check.h"

#include <engine/assets/glb.h>
#include <engine/core/file.h>
#include <engine/fracture/shatter.h>
#include <engine/scene_debris/scene_debris.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

using namespace eng;

namespace {

constexpr float kFrame = 1.0f / 60;

// Cada aresta de uma malha fechada aparece uma vez em cada sentido.
float openEdges(const Shard& shard) {
    using Point = std::tuple<long, long, long>;
    std::map<std::pair<Point, Point>, int> edges;
    float total = 0;
    const auto read = [&](const MeshData& mesh) {
        const auto key = [&](uint32_t i) {
            const Vec3 p = mesh.vertices[i].position;
            return Point{std::lround(p.x * 500), std::lround(p.y * 500), std::lround(p.z * 500)};
        };
        for (size_t i = 0; i < mesh.indices.size(); i += 3)
            for (size_t k = 0; k < 3; ++k) {
                const Point a = key(mesh.indices[i + k]), b = key(mesh.indices[i + (k + 1) % 3]);
                if (a == b) continue;
                ++total;
                ++edges[{a, b}];
                --edges[{b, a}];
            }
    };
    for (const MeshData& mesh : shard.outside) read(mesh);
    read(shard.inside);
    float open = 0;
    for (const auto& [edge, count] : edges) open += static_cast<float>(std::abs(count)) * 0.5f;
    return total > 0 ? open / total : 1;
}

void cutting() {
    const std::vector<MeshData> cube{makeCube()};
    for (const Vec3 scale : {Vec3{1, 1, 1}, Vec3{4, 3, 0.3f}, Vec3{-2, 1, 1}}) {
        const std::vector<Shard> shards = shatter(cube, scale, 14);
        CHECK(shards.size() >= 13 && shards.size() <= 14);
        float volume = 0;
        Vec3 middle;
        for (const Shard& shard : shards) {
            CHECK(shard.volume > 0 && !shard.inside.indices.empty());
            CHECK(openEdges(shard) < 0.04f);
            volume += shard.volume;
            middle += shard.center * shard.volume;
            CHECK(std::abs(shard.center.x) <= std::abs(scale.x) / 2 && std::abs(shard.center.z) <= std::abs(scale.z) / 2);
        }
        const float whole = std::abs(scale.x * scale.y * scale.z);
        CHECK(std::abs(volume - whole) < whole * 0.01f); // nada se perde nem se repete
        CHECK(length(middle) < whole * 0.02f);
        const std::vector<Shard> again = shatter(cube, scale, 14); // igual em todos os computadores
        CHECK(again.size() == shards.size() && again[3].center == shards[3].center && again[3].inside.indices == shards[3].inside.indices);
    }
    CHECK(shatter(cube, {1, 1, 1}, 1).size() == 1);
    CHECK(shatter({}, {1, 1, 1}, 5).empty());

    MeshData sheet = makeCube(); // só uma face: aberta
    sheet.indices.resize(6);
    const std::vector<Shard> torn = shatter(std::span(&sheet, 1), {2, 2, 2}, 6);
    CHECK(torn.size() >= 5);
    for (const Shard& shard : torn) CHECK(shard.volume > 0);
}

struct Person {
    ModelData model = loadGlb(readFile(std::filesystem::path(DEMO_ASSETS) / "models/person.glb"));
    RagdollPlan plan = [this] {
        RigBoxes boxes(*model.rig);
        for (const ModelPart& part : model.parts) boxes.add(*model.rig, part.mesh.vertices, part.skin);
        return planRagdoll(*model.rig, boxes);
    }();
    uint32_t node(const char* name) const { return static_cast<uint32_t>(model.rig->findNode(StringId(name))); }
    const RagdollPart* part(const char* name) const {
        const auto found = std::ranges::find(plan.parts, node(name), &RagdollPart::node);
        return found == plan.parts.end() ? nullptr : &*found;
    }
};

void planning() {
    const Person person;
    const RagdollPlan& plan = person.plan;
    CHECK(plan.parts.size() >= 11 && plan.parts.size() <= 15);
    CHECK(plan.neutral.size() == person.model.rig->nodes.size());
    float share = 0;
    for (size_t i = 0; i < plan.parts.size(); ++i) {
        const RagdollPart& part = plan.parts[i];
        share += part.share;
        CHECK(part.parent < static_cast<int>(i) && (i == 0) == (part.parent < 0));
        CHECK(part.size.x > 0 && part.size.y > 0 && part.size.z > 0 && part.cone >= 15 && part.cone <= 85);
    }
    CHECK(std::abs(share - 1) < 0.001f);
    const RagdollPart* shin = person.part("ShinL");
    const RagdollPart* head = person.part("Head");
    CHECK(shin && head);
    if (!shin || !head) return;
    CHECK(plan.parts[static_cast<size_t>(shin->parent)].node == person.node("LegL"));
    CHECK(shin->axis.y < -0.9f && shin->size.y > shin->size.x);
    CHECK(shin->cone > 30 && head->cone < 40); // o joelho dobra muito; o pescoço, pouco
    // O meio do joelho é dobrado: esticada, a perna está quase no limite, e não dobra para a frente.
    const Quat bend = [&] {
        Vec3 p, s;
        Quat thigh, own;
        decompose(plan.neutral[person.node("LegL")], p, thigh, s);
        decompose(plan.neutral[shin->node], p, own, s);
        return inverse(thigh) * own;
    }();
    const float angle = 2 * std::acos(std::min(std::abs(bend.w), 1.0f)) / radians(1);
    CHECK(angle > 20 && shin->cone - angle < 25);

    Rig stick; // um nó só: não há o que amolecer
    stick.nodes.push_back({});
    CHECK(planRagdoll(stick, RigBoxes(stick)).parts.empty());
}

struct Stage {
    Person person;
    World world;
    PhysicsWorld physics{world, PhysicsWorld::Mode::Follow};
    SceneAnimation animation{[this](StringId asset) { return asset == StringId("person") ? &*person.model.rig : nullptr; }};
    std::map<std::tuple<uint32_t, float, uint32_t>, std::unique_ptr<std::vector<Shard>>> shards;
    SceneDebris debris{{.plan = [this](StringId asset) { return asset == StringId("person") ? &person.plan : nullptr; },
                        .shards = [this](StringId asset, Vec3 scale, uint32_t pieces) -> const std::vector<Shard>* {
                            const MeshData cube = makeCube();
                            auto& cached = shards[{asset.value(), scale.x, pieces}];
                            if (!cached) cached = std::make_unique<std::vector<Shard>>(shatter(std::span(&cube, 1), scale, pieces));
                            return cached.get();
                        },
                        .meshes = [](StringId) { return makeCube(); },
                        .terrains = {},
                        .tiles = {}}};

    Entity box(Vec3 position, Vec3 scale) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {position, {}, scale});
        world.add<Body>(entity);
        return entity;
    }
    void run(float seconds) {
        for (float t = 0; t < seconds; t += kFrame) {
            physics.step(kFrame);
            animation.update(world, kFrame);
            debris.update(world, physics, animation, kFrame);
        }
    }
    Entity stand(Vec3 position) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {position});
        world.add<Model>(entity, {.asset = StringId("person"), .offset = {0, -1, 0}});
        world.add<Gait>(entity);
        world.add<Moving>(entity);
        return entity;
    }
    Vec3 at(Entity entity, const char* node) const {
        const Transform place = animation.modelPlace(world, entity);
        const Vec3 p = column(animation.nodes(entity)[person.node(node)], 3);
        return place.position + rotate(place.rotation, p * place.scale);
    }
};

void collapsing() {
    Stage stage;
    const Entity floor = stage.box({0, -0.5f, 0}, {40, 1, 40});
    const Entity person = stage.stand({0, 1, 0});
    stage.run(0.5f);
    CHECK(stage.debris.bodyCount() == 0); // nada custa antes do primeiro tombo
    const Vec3 head = stage.at(person, "Head");
    CHECK(head.y > 1.3f);
    const float thigh = length(stage.at(person, "LegL") - stage.at(person, "ShinL"));

    stage.world.add<Ragdoll>(person, {.push = {5, 0, 0}, .part = StringId("Spine")});
    stage.run(kFrame);
    CHECK(length(stage.at(person, "Head") - head) < 0.25f); // cai a partir de onde estava
    CHECK(stage.debris.bodyCount() == stage.person.plan.parts.size());
    stage.run(4);
    CHECK(stage.at(person, "Head").y < 0.7f && stage.at(person, "Hips").y < 0.6f); // no chão
    CHECK(stage.at(person, "Head").y > -0.1f && stage.at(person, "FootL").y > -0.15f && stage.at(person, "HandR").y > -0.15f);
    CHECK(stage.at(person, "Hips").x > 0.3f); // para onde foi empurrado
    CHECK(std::abs(length(stage.at(person, "LegL") - stage.at(person, "ShinL")) - thigh) < 0.05f); // não se estica
    CHECK(stage.world.get<Transform>(person).position == Vec3(0, 1, 0)); // a partida não sabe de nada
    CHECK(stage.debris.activeCount() == 0); // parado, não custa

    // Sem o chão, volta a cair.
    const float lying = stage.at(person, "Hips").y;
    stage.world.destroy(floor);
    stage.run(0.8f);
    CHECK(stage.at(person, "Hips").y < lying - 1);

    stage.world.remove<Ragdoll>(person); // levanta aos poucos
    stage.run(0.1f);
    CHECK(stage.debris.bodyCount() == 0);
    stage.run(0.6f);
    CHECK(length(stage.at(person, "Head") - head) < 0.1f);

    stage.world.add<Ragdoll>(person);
    stage.run(0.1f);
    stage.world.destroy(person);
    stage.run(0.1f);
    CHECK(stage.debris.bodyCount() == 0);
}

void shattering() {
    Stage stage;
    stage.box({0, -0.5f, 0}, {40, 1, 40});
    const Entity wall = stage.world.create();
    stage.world.add<Transform>(wall, {{0, 2, 0}, {}, {4, 4, 0.4f}});
    stage.world.add<Model>(wall);
    stage.world.add<Breakable>(wall, {.pieces = 16, .seconds = 3});
    stage.run(0.1f);
    CHECK(stage.debris.bodyCount() == 0 && stage.shards.size() == 1); // os pedaços já estão calculados
    stage.world.add<Broken>(wall, {.point = {0, 2, 1}, .velocity = {}, .force = 6});
    stage.run(kFrame);
    const size_t pieces = stage.debris.bodyCount();
    CHECK(pieces >= 14 && stage.debris.chunks().size() == pieces);
    stage.world.destroy(wall); // o servidor já o esqueceu; os pedaços ficam
    stage.run(1.5f);
    CHECK(stage.debris.bodyCount() == pieces);
    size_t behind = 0;
    for (const SceneDebris::Chunk& chunk : stage.debris.chunks()) {
        CHECK(chunk.place.position.y > -0.05f && chunk.place.scale.x == 1);
        behind += chunk.place.position.z < 0;
    }
    CHECK(behind > pieces * 3 / 4); // para longe da batida
    stage.run(1.2f);
    CHECK(stage.debris.chunks().size() == pieces && stage.debris.chunks()[0].place.scale.x < 1); // encolhem
    stage.run(0.5f);
    CHECK(stage.debris.bodyCount() == 0 && stage.debris.chunks().empty());

    const Entity other = stage.world.create();
    stage.world.add<Transform>(other, {{0, 2, 0}});
    stage.world.add<Model>(other);
    stage.world.add<Broken>(other);
    stage.run(0.1f);
    CHECK(stage.debris.bodyCount() > 0);
    stage.debris.clear();
    CHECK(stage.debris.bodyCount() == 0 && stage.debris.chunks().empty());
}

// Um pé em um degrau, outro no chão.
void feetOnSteps() {
    Stage stage;
    stage.box({0, -0.5f, 0}, {40, 1, 40});
    stage.box({-1, 0.15f, 0}, {2, 0.3f, 4}); // degrau à esquerda de quem olha para -Z
    const Entity person = stage.stand({0, 1.3f, 0}); // na altura do degrau
    const auto ground = [&](Vec3 from, Vec3 path, Entity self) -> std::optional<GroundPoint> {
        const auto hit = stage.physics.raycast(from, path, self);
        return hit ? std::optional(GroundPoint{hit->position, hit->normal}) : std::nullopt;
    };
    const auto run = [&](float seconds) {
        for (float t = 0; t < seconds; t += kFrame) {
            stage.physics.step(kFrame);
            stage.animation.update(stage.world, kFrame);
            stage.animation.plantFeet(stage.world, kFrame, ground, [](StringId) { return 0.0f; });
        }
    };
    run(0.5f);
    const float left = stage.at(person, "FootL").y, right = stage.at(person, "FootR").y, hips = stage.at(person, "Hips").y;
    CHECK(std::abs(left - right) < 0.05f);
    stage.world.add<Feet>(person);
    run(1);
    const bool leftOnStep = stage.at(person, "FootL").x < 0;
    const float high = leftOnStep ? stage.at(person, "FootL").y : stage.at(person, "FootR").y;
    const float low = leftOnStep ? stage.at(person, "FootR").y : stage.at(person, "FootL").y;
    CHECK(std::abs(high - left) < 0.06f && std::abs(high - low - 0.3f) < 0.06f);
    CHECK(std::abs(hips - stage.at(person, "Hips").y - 0.3f) < 0.05f); // o corpo desce para o outro alcançar
    const Vec3 knee = stage.at(person, leftOnStep ? "ShinL" : "ShinR");
    const Vec3 hip = stage.at(person, leftOnStep ? "LegL" : "LegR");
    CHECK(std::abs(knee.z - hip.z) > 0.1f); // a perna de cima se dobrou
    stage.world.get<Moving>(person).grounded = false; // no ar, volta ao normal
    run(1);
    CHECK(std::abs(stage.at(person, "FootL").y - stage.at(person, "FootR").y) < 0.1f);
}

} // namespace

int main() {
    cutting();
    planning();
    collapsing();
    shattering();
    feetOnSteps();
    return testResult();
}
