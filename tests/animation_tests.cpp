#include "check.h"

#include <engine/animation/library.h>
#include <engine/animation/pose_data.h>
#include <engine/assets/glb.h>
#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_animation/scene_animation.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eng;

namespace {

bool near(Vec3 a, Vec3 b, float tolerance = 1e-3f) { return length(a - b) < tolerance; }
bool near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) < tolerance; }

std::vector<std::byte> personFile() { return readFile(std::filesystem::path(DEMO_ASSETS) / "models" / "person.glb"); }

// Monta um .glb com os trechos de dados na ordem dada: cada um vira um bufferView.
std::vector<std::byte> makeGlb(const std::string& parts, const std::vector<std::vector<std::byte>>& blobs) {
    std::string views;
    ByteWriter binary;
    for (const auto& blob : blobs) {
        views += (views.empty() ? "" : ",") + std::string(R"({"buffer":0,"byteOffset":)") + std::to_string(binary.size()) +
                 R"(,"byteLength":)" + std::to_string(blob.size()) + "}";
        binary.bytes(blob);
        while (binary.size() % 4) binary.u8(0);
    }
    std::string json = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"bufferViews":[)" + views + "]," + parts + "}";
    while (json.size() % 4) json += ' ';
    ByteWriter out;
    for (const size_t value : {size_t{0x46546C67}, size_t{2}, 28 + json.size() + binary.size(), json.size(), size_t{0x4E4F534A}})
        out.u32(static_cast<uint32_t>(value));
    out.bytes(std::as_bytes(std::span(json)));
    out.u32(static_cast<uint32_t>(binary.size()));
    out.u32(0x004E4942);
    out.bytes(binary.data());
    return {out.data().begin(), out.data().end()};
}
std::vector<std::byte> floats(std::initializer_list<float> values) {
    ByteWriter out;
    for (const float value : values) out.f32(value);
    return {out.data().begin(), out.data().end()};
}
std::vector<std::byte> small(std::initializer_list<int> values) {
    std::vector<std::byte> out;
    for (const int value : values) out.push_back(static_cast<std::byte>(value));
    return out;
}

// Um triângulo preso a dois ossos: o de cima gira ou anda, conforme a interpolação pedida.
std::string twoBones(const std::string& animations) {
    return R"("nodes":[{"name":"Root","children":[1,2]},{"name":"Low","children":[3]},{"mesh":0,"skin":0},
        {"name":"High","translation":[0,1,0]}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
        "skins":[{"joints":[1,3],"inverseBindMatrices":3}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
            {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
            {"bufferView":2,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"},
            {"bufferView":3,"componentType":5126,"count":2,"type":"MAT4"},
            {"bufferView":4,"componentType":5126,"count":2,"type":"SCALAR"},
            {"bufferView":5,"componentType":5126,"count":2,"type":"VEC3"},
            {"bufferView":6,"componentType":5126,"count":6,"type":"VEC3"}])" + animations;
}
const std::vector<std::vector<std::byte>>& twoBonesData() {
    static const std::vector<std::vector<std::byte>> data{
        floats({0, 0, 0, 1, 1, 0, 0, 2, 0}),
        small({0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0}),
        small({255, 0, 0, 0, 128, 128, 0, 0, 255, 0, 0, 0}),
        floats({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1}),
        floats({0.5f, 2.5f}), // começa em 0,5: a leitura leva a zero
        floats({0, 1, 0, 4, 1, 0}),
        floats({0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 4, 1, 0, 0, 0, 0}),
    };
    return data;
}
std::string moving(const char* mode, int output) {
    return std::string(R"({"name":"Arm|)") + mode + R"(","samplers":[{"input":4,"output":)" + std::to_string(output) +
           R"(,"interpolation":")" + mode + R"("}],"channels":[{"sampler":0,"target":{"node":3,"path":"translation"}}]})";
}

void reading() {
    const ModelData model = loadGlb(makeGlb(twoBones(R"(,"animations":[)" + moving("LINEAR", 5) + "," + moving("STEP", 5) + "," +
                                                     moving("CUBICSPLINE", 6) + "]"), twoBonesData()));
    CHECK(model.rig && model.rig->nodes.size() == 4 && model.rig->bones.size() == 2 && model.rig->clips.size() == 3);
    const Rig& rig = *model.rig;
    CHECK(rig.clips[0].name == StringId("LINEAR") && near(rig.clips[0].seconds, 2) && rig.findClip(StringId("STEP")) == 1);
    const int high = rig.findNode(StringId("High"));
    CHECK(high > rig.findNode(StringId("Low")) && rig.findNode(StringId("Nada")) == -1);
    const SkinVertex& middle = model.parts.at(0).skin.at(1);
    CHECK(middle.weights[0] + middle.weights[1] == 255 && middle.bones[1] == 1);

    Pose pose;
    const auto x = [&](size_t clip, float seconds) {
        sampleClip(rig, rig.clips[clip], seconds, pose);
        return pose[static_cast<size_t>(high)].position.x;
    };
    CHECK(near(x(0, 0), 0) && near(x(0, 1), 2) && near(x(0, 9), 4) && near(x(0, -1), 0));
    CHECK(near(x(1, 1.9f), 0) && near(x(1, 2), 4));
    CHECK(near(x(2, 1), 2) && near(x(2, 0.5f), 4 * (3 * 0.0625f - 2 * 0.015625f), 0.01f)); // curva suave
    const MeshData rest = restMesh(model, model.parts[0]);
    CHECK(near(rest.vertices[1].position, {1, 1, 0}) && near(rest.vertices[2].position, {0, 2, 0}));

    // Sem animação, vira um modelo comum.
    const ModelData still = loadGlb(makeGlb(twoBones(""), twoBonesData()));
    CHECK(!still.rig && still.parts.at(0).skin.empty() && near(still.parts[0].mesh.vertices[2].position, {0, 2, 0}));
    for (const char* broken : {R"("skins":[{"joints":[1],)", R"("skins":[{"joints":[1,99],)", R"("skins":[{"joints":[],)"}) {
        std::string text = twoBones("");
        text.replace(text.find(R"("skins":[{"joints":[1,3],)"), std::string(R"("skins":[{"joints":[1,3],)").size(), broken);
        bool refused = false;
        try {
            loadGlb(makeGlb(text, twoBonesData()));
        } catch (const std::runtime_error&) {
            refused = true;
        }
        CHECK(refused);
    }
}

void demoPerson() {
    const auto file = personFile();
    const ModelData model = loadGlb(file);
    CHECK(model.rig && model.rig->clips.size() == 8 && model.parts.size() == 4);
    CHECK(model.parts[0].tinted && !model.parts[1].tinted); // só o material "Tint"
    float low = 1, high = 1;
    for (const ModelPart& part : model.parts) {
        CHECK(part.skin.size() == part.mesh.vertices.size());
        for (const Vertex& vertex : restMesh(model, part).vertices) {
            low = std::min(low, vertex.position.y);
            high = std::max(high, vertex.position.y);
        }
    }
    CHECK(near(low, 0, 0.01f) && near(high, 1.98f, 0.01f));

    // Arquivo danificado nunca pode derrubar o programa: ou carrega, ou lança.
    std::mt19937 random(5);
    for (int i = 0; i < 1500; ++i) {
        std::vector<std::byte> damaged = file;
        if (i % 4 == 0) damaged.resize(random() % damaged.size());
        else
            for (int k = 0; k < 4; ++k) damaged[random() % (k == 0 ? damaged.size() : 24000)] = static_cast<std::byte>(random());
        try {
            const ModelData loaded = loadGlb(damaged);
            if (!loaded.rig) continue;
            Pose pose;
            for (const Clip& clip : loaded.rig->clips) sampleClip(*loaded.rig, clip, clip.seconds / 2, pose);
        } catch (const std::runtime_error&) {
        }
    }
}

void matrices() {
    const Quat turn = fromEuler({30, -140, 75});
    for (const Vec3 scale : {Vec3{1, 1, 1}, Vec3{2, 0.5f, 3}, Vec3{-1, 1, 2}}) {
        const Mat3x4 matrix = composeAffine({1, 2, 3}, turn, scale);
        CHECK(near(transformPoint(matrix, {4, 5, 6}), rotate(turn, Vec3{4, 5, 6} * scale) + Vec3{1, 2, 3}, 1e-4f));
        Vec3 position, size;
        Quat rotation;
        decompose(matrix, position, rotation, size);
        CHECK(near(position, {1, 2, 3}) && near(size, scale) && mirrors(matrix) == (scale.x < 0));
        CHECK(near(rotate(rotation, {1, 2, 3}), rotate(turn, {1, 2, 3})));
    }
    const Mat3x4 a = composeAffine({1, 0, 0}, turn, {1, 2, 1}), b = composeAffine({0, 3, 0}, fromEuler({0, 90, 0}), {1, 1, 1});
    CHECK(near(transformPoint(a * b, {1, 2, 3}), transformPoint(a, transformPoint(b, {1, 2, 3})), 1e-4f));
}

// Um nó que anda em X; cada animação o leva a um lugar fixo.
Rig simpleRig() {
    Rig rig;
    rig.nodes = {{StringId("Body"), -1, {}}, {StringId("Arm"), 0, {}}};
    const auto clip = [&](const char* name, float seconds, float x, float arm) {
        const auto still = [&](uint32_t node, float value) {
            return ClipTrack{node, ClipTrack::Target::Position, false, {0, seconds}, {{value, 0, 0, 0}, {value, 0, 0, 0}}};
        };
        rig.clips.push_back({StringId(name), seconds, {still(0, x), still(1, arm)}});
    };
    clip("Idle", 1, 0, 0);
    clip("Walk", 1, 10, 0);
    clip("Run", 0.5f, 20, 0);
    clip("Air", 0.3f, 30, 0);
    clip("Hit", 1, 100, 5);
    return rig;
}

void animator() {
    const Rig rig = simpleRig();
    Animator animator;
    AnimatorInput input{.walks = true, .idle = 0, .walk = 1, .run = 2, .air = 3, .walkSpeed = 2, .runSpeed = 6};
    std::vector<Mat3x4> nodes;
    const auto run = [&](float seconds) {
        for (float t = 0; t < seconds; t += 1.0f / 60) animator.update(rig, input, 1.0f / 60);
        animator.evaluate(rig, nodes);
    };
    const auto body = [&] { return column(nodes[0], 3).x; };
    const auto arm = [&] { return column(nodes[1], 3).x - body(); };
    run(1);
    CHECK(near(body(), 0));
    input.pace = 1; // metade do andar
    run(1);
    CHECK(near(body(), 5, 0.01f));
    input.pace = 4; // entre andar e correr
    run(1);
    CHECK(near(body(), 15, 0.01f));
    input.pace = 50;
    run(1);
    CHECK(near(body(), 20, 0.01f));

    input.grounded = false;
    run(0.05f);
    CHECK(near(body(), 20, 0.01f)); // um degrau não é um pulo
    run(0.1f);
    CHECK(body() > 20.5f && body() < 29.5f); // no meio da troca
    run(1);
    CHECK(near(body(), 30));
    input.grounded = true;
    run(1);
    CHECK(near(body(), 20, 0.01f));

    // Ação só no braço, uma vez; depois a mesma no corpo todo.
    input.action = 4;
    input.part = 1;
    input.times = 1;
    run(0.5f);
    CHECK(near(body(), 20, 0.01f) && near(arm(), 5) && animator.acting());
    run(0.7f);
    CHECK(near(arm(), 0) && !animator.acting());
    input.part = -1;
    input.times = 2;
    run(0.5f);
    CHECK(near(body(), 100) && near(arm(), 5));
    run(1);

    input.clip = 1; // escolhida pelo jogo: vale no lugar do andar
    input.blend = 0.5f;
    run(0.25f);
    CHECK(body() > 11 && body() < 19);
    run(1);
    CHECK(near(body(), 10));
    input.clip = -1;
    run(1);
    CHECK(near(body(), 20, 0.01f));

    // Do meio, do fim para trás e de novo.
    Rig moving = simpleRig();
    ClipTrack path = moving.clips[1].tracks[0];
    path.times = {0, 1};
    path.values = {{0, 0, 0, 0}, {10, 0, 0, 0}};
    moving.clips[1].tracks[0] = path;
    Animator exact;
    AnimatorInput order{.clip = 1, .loop = false, .blend = 0, .start = 0.5f};
    const auto at = [&](float seconds) {
        exact.update(moving, order, seconds);
        exact.evaluate(moving, nodes);
        return column(nodes[0], 3).x;
    };
    CHECK(near(at(0), 5, 0.01f) && near(at(0.2f), 7, 0.01f));
    order.again = 1;
    CHECK(near(at(0), 5, 0.01f));
    order = {.clip = 1, .speed = -1, .loop = false, .blend = 0, .again = 2};
    CHECK(near(at(0), 10, 0.01f) && near(at(0.3f), 7, 0.01f));

    // Quem chega depois não vê ações antigas.
    Animator late;
    late.update(rig, input, 0.1f);
    CHECK(!late.acting());
}

void attachments() {
    const ModelData model = loadGlb(personFile());
    const StringId asset("models/person.glb");
    SceneAnimation animation([&](StringId name) { return name == asset ? &*model.rig : nullptr; });
    World world;
    const Entity person = world.create();
    world.add<Transform>(person, {.position = {10, 1, 0}});
    world.add<Model>(person, {.asset = asset, .offset = {0, -1, 0}, .rotation = fromEuler({0, 180, 0})});
    const Entity hat = world.create();
    world.add<Transform>(hat, {.position = {0, 0.5f, 0}, .scale = {2, 2, 2}});
    world.add<Attachment>(hat, {.bone = StringId("Head"), .owner = person});
    const Entity gem = world.create(); // presa ao chapéu, que não tem modelo
    world.add<Transform>(gem, {.position = {0, 0.1f, 0}});
    setParent(world, gem, hat);

    animation.update(world, 0.1f);
    CHECK(animation.nodes(person).empty());
    CHECK(near(animation.place(world, hat).position, {10, 2, 0}, 0.01f)); // cabeça em 1,5 a partir dos pés
    CHECK(near(animation.place(world, gem).position, {10, 2.2f, 0}, 0.01f));
    CHECK(near(animation.modelPlace(world, person).position, {10, 0, 0}));

    world.add<Animation>(person, {.clip = StringId("Sit")});
    for (int i = 0; i < 60; ++i) animation.update(world, 1.0f / 60);
    CHECK(!animation.nodes(person).empty());
    CHECK(near(animation.place(world, hat).position.y, 1.58f, 0.03f)); // desceu junto

    // Presos em círculo, ou a quem não existe mais: não trava.
    world.add<Attachment>(person, {.bone = {}, .owner = hat});
    animation.update(world, 0.1f);
    animation.place(world, hat);
    world.remove<Attachment>(person);
    world.destroy(person);
    animation.update(world, 0.1f);
    CHECK(near(animation.place(world, hat).position, {0, 0.5f, 0}) && animation.nodes(person).empty());
}

// Os esqueletos para quem não desenha nada: cada arquivo é lido uma vez, no primeiro pedido.
void library() {
    RigLibrary rigs(DEMO_ASSETS);
    const Rig* person = rigs.find(StringId("models/person.glb"));
    CHECK(person && person->findNode(StringId("HandL")) >= 0);
    CHECK(rigs.find(StringId("models/tree.glb")) == nullptr); // não tem esqueleto
    CHECK(rigs.find(StringId("models/person.glb")) == person);
    for (const char* wrong : {"models/nada.glb", "../fora.glb"}) {
        bool failed = false;
        try {
            rigs.find(StringId(wrong));
        } catch (const std::runtime_error&) {
            failed = true;
        }
        CHECK(failed);
    }
}

// Model::without tira partes, com o que depende delas; Model::only deixa só as pedidas. O que some encolhe no próprio lugar.
void missingParts() {
    const ModelData model = loadGlb(personFile());
    const Rig& rig = *model.rig;
    SceneAnimation animation([&](StringId) { return &rig; });
    World world;
    const Entity person = world.create();
    world.add<Transform>(person);
    world.add<Model>(person, {.asset = StringId("models/person.glb")});
    world.add<Animation>(person, {.clip = StringId("Sit"), .speed = 0});
    const auto node = [&](const char* name) { return animation.nodes(person)[static_cast<size_t>(rig.findNode(StringId(name)))]; };
    const auto shown = [&](const char* without, const char* only) {
        Model& look = world.get<Model>(person);
        look.without = StringId(without);
        look.only = StringId(only);
        animation.update(world, 1);
        std::string names;
        for (const char* name : {"Head", "ArmL", "HandL", "HandR"})
            if (length(column(node(name), 0)) > 0.1f) names += std::string(name) + " ";
        return names;
    };
    CHECK(shown("", "") == "Head ArmL HandL HandR ");
    const Vec3 hand = column(node("HandL"), 3);
    CHECK(shown("ArmL", "") == "Head HandR " && near(column(node("HandL"), 3), hand));
    CHECK(shown("Head, HandL,Nada", "") == "ArmL HandR ");
    CHECK(shown("", "ArmL") == "ArmL HandL ");
    CHECK(shown("HandL", "ArmL,Head") == "Head ArmL ");
    CHECK(shown("", "Nada").empty());
}

// Gaze vira uma parte por cima da animação; com várias na lista, cada uma vira só o quinhão dela, e a última soma tudo.
void gazes() {
    const ModelData model = loadGlb(personFile());
    const Rig& rig = *model.rig;
    SceneAnimation animation([&](StringId) { return &rig; });
    World world;
    const Entity person = world.create();
    world.add<Transform>(person);
    world.add<Model>(person, {.asset = StringId("models/person.glb")});
    world.add<Animation>(person, {.clip = StringId("Sit"), .speed = 0});
    const auto axis = [&](const char* name) { return normalize(column(animation.nodes(person)[static_cast<size_t>(rig.findNode(StringId(name)))], 1)); };
    const auto turned = [](Vec3 from, Vec3 to) { return std::acos(std::clamp(dot(from, to), -1.0f, 1.0f)) / radians(1.0f); };
    animation.update(world, 1);
    const Vec3 arm = axis("ArmL"), hand = axis("HandL"), other = axis("HandR");
    const auto expected = [&](Vec3 from, float yaw) { return turned(from, rotate(axisAngle({0, 1, 0}, radians(yaw)), from)); };
    world.add<Gaze>(person, {.part = StringId("ArmL"), .yaw = 60});
    animation.update(world, 1);
    CHECK(near(turned(arm, axis("ArmL")), expected(arm, 60), 0.5f) && near(turned(hand, axis("HandL")), expected(hand, 60), 0.5f) && near(turned(other, axis("HandR")), 0, 0.5f));
    world.get<Gaze>(person).part = StringId("ArmL, HandL");
    animation.update(world, 1);
    CHECK(near(turned(arm, axis("ArmL")), expected(arm, 30), 0.5f) && near(turned(hand, axis("HandL")), expected(hand, 60), 0.5f));
}

// Uma pose dada pronta: cada parte em relação à de cima ou ao modelo, com ou sem o lugar, e no meio do caminho entre duas.
void givenPose() {
    Rig rig; // um braço de 1 m para cima, com a mão meio metro à frente dele e um dedo na ponta
    rig.nodes = {{StringId("Arm"), -1, {.position = {0, 1, 0}}}, {StringId("Hand"), 0, {.position = {0, 0, 0.5f}}}, {StringId("Finger"), 1, {.position = {0, 0, 0.1f}}}};
    rig.clips.push_back({StringId("Rise"), 1, {{0, ClipTrack::Target::Position, false, {0}, {{0, 7, 0, 0}}}}});
    const auto numbers = [](std::initializer_list<NodePose> parts, bool places) {
        std::vector<float> all;
        for (const NodePose& part : parts) {
            all.insert(all.end(), {part.rotation.x, part.rotation.y, part.rotation.z, part.rotation.w});
            if (places) all.insert(all.end(), {part.position.x, part.position.y, part.position.z});
        }
        return all;
    };
    const Quat left = axisAngle({0, 1, 0}, radians(90)); // +Z vai para +X
    std::vector<Mat3x4> nodes;
    const auto at = [&](size_t part) { return column(nodes[part], 3); };

    // Relativa: o braço vira e leva o resto; a mão estica.
    auto data = packPose(numbers({{{0, 2, 0}, left}, {{0, 0, 0.8f}}, {{0, 0, 0.1f}}}, true), 3);
    CHECK(placePose(rig, data, true, nodes));
    CHECK(near(at(0), {0, 2, 0}) && near(at(1), {0.8f, 2, 0}) && near(at(2), {0.9f, 2, 0}));
    CHECK(placePose(rig, packPose(numbers({{{}, left}, {}, {}}, false), 3), true, nodes)); // só os giros: os lugares são os de repouso
    CHECK(near(at(0), {0, 1, 0}) && near(at(1), {0.5f, 1, 0}) && near(at(2), {0.6f, 1, 0}));

    // Em relação ao modelo: cada parte fica onde foi posta; sem o lugar, continua presa à de cima.
    CHECK(placePose(rig, data, false, nodes));
    CHECK(near(at(0), {0, 2, 0}) && near(at(1), {0, 0, 0.8f}) && near(column(nodes[0], 2), {1, 0, 0}) && near(column(nodes[1], 2), {0, 0, 1}));
    CHECK(placePose(rig, packPose(numbers({{{}, left}, {}, {}}, false), 3), false, nodes));
    CHECK(near(at(1), {0.5f, 1, 0}) && near(at(2), {0.5f, 1, 0.1f}));

    // No meio do caminho; um giro e o seu oposto são o mesmo, e o caminho é o mais curto.
    const auto before = packPose(numbers({{{0, 1, 0}}, {{0, 0, 0.5f}}, {{0, 0, 0.1f}}}, true), 3);
    const Quat opposite{-left.x, -left.y, -left.z, -left.w};
    data = packPose(numbers({{{0, 3, 0}, opposite}, {{0, 0, 0.5f}}, {{0, 0, 0.1f}}}, true), 3);
    CHECK(placePose(rig, data, true, nodes, before, 0.5f));
    CHECK(near(at(0), {0, 2, 0}) && near(column(nodes[0], 2), {std::sqrt(0.5f), 0, std::sqrt(0.5f)}));
    CHECK(!placePose(rig, std::span(data).first(40), true, nodes) && !placePose(rig, {}, true, nodes)); // de outro modelo

    const auto refused = [&](std::vector<float> wrong, size_t parts) {
        try {
            packPose(wrong, parts);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    CHECK(refused(std::vector<float>(20), 3) && refused(std::vector<float>(7 * 58, 1), 58) && refused({}, 3) && refused({}, 0));
    CHECK(refused({0, 0, 0, std::nanf(""), 0, 0, 0}, 1) && !refused(std::vector<float>(7 * 57, 1), 57) && !refused(std::vector<float>(4 * 100, 0), 100));

    // Na cena: vale no lugar da animação, com o que se prende a ela e as partes que somem; sem ela, a animação volta.
    SceneAnimation animation([&](StringId) { return &rig; });
    World world;
    const Entity doll = world.create(), ring = world.create();
    world.add<Transform>(doll, {.position = {10, 0, 0}});
    world.add<Model>(doll);
    world.add<Animation>(doll, {.clip = StringId("Rise"), .blend = 0});
    world.add<Transform>(ring);
    world.add<Attachment>(ring, {.bone = StringId("Finger"), .owner = doll});
    ScriptPose& worn = world.add<ScriptPose>(doll, {.parts = Blob(data), .relative = true, .before = Blob(before), .mix = 0});
    animation.update(world, 0.1f);
    CHECK(near(animation.place(world, ring).position, {10, 1, 0.6f}));
    worn.mix = 1;
    animation.update(world, 0.1f);
    CHECK(near(animation.place(world, ring).position, {10.6f, 3, 0}));
    world.get<Model>(doll).without = StringId("Hand");
    animation.update(world, 0.1f);
    CHECK(length(column(animation.nodes(doll)[2], 0)) == 0 && length(column(animation.nodes(doll)[0], 0)) > 0.9f);
    world.remove<ScriptPose>(doll);
    animation.update(world, 0.1f);
    CHECK(near(column(animation.nodes(doll)[0], 3), {0, 7, 0}));
    world.remove<Animation>(doll); // só a pose também basta
    world.add<ScriptPose>(doll, {.parts = Blob(before), .relative = true});
    animation.update(world, 0.1f);
    CHECK(near(column(animation.nodes(doll)[0], 3), {0, 1, 0}));
}

// Uma pose guarda qualquer giro e lugar com folga menor que um décimo de milímetro por metro.
void posePrecision() {
    Rig rig;
    rig.nodes = {{StringId("A"), -1, {}}, {StringId("B"), -1, {}}};
    std::vector<Mat3x4> nodes;
    bool close = true;
    for (int i = 0; i < 400; ++i) {
        const auto wave = [&](int k) { return std::sin(static_cast<float>(i * 7 + k * 13)); };
        const Quat turn = normalize(Quat{wave(1), wave(2), wave(3), wave(4)});
        const Vec3 at{wave(5) * 2, wave(6) * 2, wave(7) * 2};
        const std::vector<float> numbers{turn.x, turn.y, turn.z, turn.w, at.x, at.y, at.z, 0, 0, 0, 1, 2, 0, 0};
        close = close && placePose(rig, packPose(numbers, 2), false, nodes) && near(column(nodes[0], 3), at, 1e-4f) && near(column(nodes[1], 2), {0, 0, 1}, 1e-6f);
        for (int axis = 0; axis < 3; ++axis) close = close && near(column(nodes[0], axis), rotate(turn, {axis == 0 ? 1.0f : 0, axis == 1 ? 1.0f : 0, axis == 2 ? 1.0f : 0}), 1e-4f);
    }
    CHECK(close);
}

// Cada parte pode ter um tamanho só dela: em relação ao modelo, não passa para as de baixo; em relação à de cima, passa. Zero não aparece.
void posedSizes() {
    Rig rig; // a mão já é, no arquivo, metade do que está na malha
    rig.nodes = {{StringId("Arm"), -1, {.position = {0, 1, 0}}}, {StringId("Hand"), 0, {.position = {0, 0, 0.5f}, .scale = {0.5f, 0.5f, 0.5f}}}, {StringId("Finger"), 1, {.position = {0, 0, 0.1f}}}};
    const auto pose = [&](Vec3 arm, Vec3 hand, Vec3 finger) {
        std::vector<float> numbers;
        for (const auto& [at, size] : {std::pair{Vec3{0, 1, 0}, arm}, {Vec3{0, 1, 0.5f}, hand}, {Vec3{0, 1, 0.6f}, finger}})
            numbers.insert(numbers.end(), {0, 0, 0, 1, at.x, at.y, at.z, size.x, size.y, size.z});
        return packPose(numbers, 3);
    };
    std::vector<Mat3x4> nodes;
    const auto size = [&](size_t part) { return Vec3{length(column(nodes[part], 0)), length(column(nodes[part], 1)), length(column(nodes[part], 2))}; };
    const auto data = pose({2, 1, 0.25f}, {3, 3, 3}, {0, 0, 0});
    CHECK(placePose(rig, data, false, nodes));
    CHECK(near(size(0), {2, 1, 0.25f}) && near(size(1), {1.5f, 1.5f, 1.5f}) && size(2) == Vec3{} && near(column(nodes[2], 3), {0, 1, 0.6f}));
    CHECK(placePose(rig, data, true, nodes));
    CHECK(near(size(1), {3, 1.5f, 0.375f}) && size(2) == Vec3{});

    // Sem nenhum tamanho próprio, os dados são os de sempre; e a passagem de um a outro é aos poucos.
    const auto plain = pose({1, 1, 1}, {1, 1, 1}, {1, 1, 1});
    CHECK(plain.size() == 5 + 3 * 12 && data.size() == plain.size() + 5 + 6 + 2);
    CHECK(placePose(rig, data, false, nodes, plain, 0.5f));
    CHECK(near(size(0), {1.5f, 1, 0.625f}) && near(size(1), {1, 1, 1}) && near(size(2), {0.25f, 0.25f, 0.25f}));
    for (const size_t kept : {size_t{0}, size_t{1}, data.size() - 1}) CHECK(!placePose(rig, std::span(data).first(kept), false, nodes));

    std::vector<float> many; // 40 partes, metade com um tamanho em cada eixo
    for (int i = 0; i < 40; ++i) many.insert(many.end(), {0, 0, 0, 1, 0.1f, 0.2f, 0.3f, 1, 1, i % 2 ? 0.5f : 1.0f});
    CHECK(packPose(many, 40).size() < 640);
}

// As formas de um .glb: com nome, inteiras, só com os vértices que mudam ou vazias. Só os scripts as movem.
void shapes() {
    const std::string accessors = R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
        {"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC3"},
        {"bufferView":3,"componentType":5126,"count":3,"type":"VEC3"},
        {"componentType":5126,"count":3,"type":"VEC3","sparse":{"count":1,"indices":{"bufferView":4,"componentType":5121},"values":{"bufferView":5}}},
        {"componentType":5126,"count":3,"type":"VEC3"}])";
    const std::vector<std::vector<std::byte>> data{floats({0, 0, 0, 1, 0, 0, 0, 1, 0}), floats({0, 0, 1, 0, 0, 1, 0, 0, 1}), floats({0, 0, 1, 0, 0, 2, 0, 0, 3}),
                                                   floats({1, 0, -1, 0, 0, 0, 0, 0, 0}), small({2}), floats({0, 4, 0})};
    const auto face = [&](const char* attributes) {
        return std::string(R"("nodes":[{"name":"Head","children":[1]},{"name":"Skin","mesh":0,"translation":[10,0,0]}],
            "meshes":[{"primitives":[{"attributes":)") + attributes + R"(,"targets":[{"POSITION":2,"NORMAL":3},{"POSITION":5},{"POSITION":4}]}],
            "weights":[0,0,0.5],"extras":{"targetNames":["Smile","Nada","Blink"]}}],)" + accessors;
    };
    const ModelData model = loadGlb(makeGlb(face(R"({"POSITION":0,"NORMAL":1})"), data));
    CHECK(model.rig && model.rig->clips.empty() && model.rig->shapes.size() == 3);
    if (!model.rig) return;
    const Rig& rig = *model.rig;
    CHECK(rig.findShape(StringId("Blink")) == 2 && rig.findShape(StringId("Outra")) == -1 && rig.shapes[2].rest == 0.5f);
    const ModelPart& part = model.parts.at(0);
    CHECK((part.shapeSlots == std::vector<uint32_t>{0, 2}) && part.shapes.size() == 6); // a que não muda nada fica de fora
    CHECK(near(part.shapes[2].position, {0, 0, 2}) && near(part.shapes[5].position, {0, 4, 0}) && near(part.shapes[3].position, {}));
    CHECK(near(unpackNormalChange(part.shapes[0].normal), {1, 0, -1}, 0.003f));
    const MeshData rest = restMesh(model, part);
    CHECK(near(rest.vertices[2].position, {10, 3, 0}) && near(rest.vertices[1].position, {11, 0, 0}));

    // Sem normais no arquivo, cada triângulo tem os seus vértices, e as formas vão junto.
    const ModelData flat = loadGlb(makeGlb(face(R"({"POSITION":0})") , data));
    CHECK(flat.parts.at(0).shapes.size() == 6 && near(flat.parts[0].shapes[5].position, {0, 4, 0}));
    for (const auto& [from, to] : {std::pair{R"("sparse":{"count":1)", R"("sparse":{"count":4)"}, {R"("bufferView":2,"componentType":5126,"count":3)", R"("bufferView":2,"componentType":5126,"count":2)"}}) {
        std::string text = face(R"({"POSITION":0,"NORMAL":1})");
        text.replace(text.find(from), std::string(from).size(), to);
        bool refused = false;
        try {
            loadGlb(makeGlb(text, data));
        } catch (const std::runtime_error&) {
            refused = true;
        }
        CHECK(refused);
    }

    std::vector<float> weights(3);
    const auto is = [&](float a, float b, float c) { return near(weights[0], a) && near(weights[1], b) && near(weights[2], c); };
    readShapes(rig, {}, weights); // os do arquivo
    CHECK(is(0, 0, 0.5f));
    const auto before = packShapes(std::vector<float>{-1, 0.25f}, 3), after = packShapes(std::vector<float>{1, 0.25f, 1}, 3);
    readShapes(rig, before, weights);
    CHECK(is(-1, 0.25f, 0));
    readShapes(rig, after, weights, before, 0.25f);
    CHECK(is(-0.5f, 0.25f, 0.25f));
    readShapes(rig, std::span(after).first(4), weights, before, 0.25f); // de outro modelo
    CHECK(is(0, 0, 0.5f));
    for (const std::vector<float>& wrong : {std::vector<float>(4), std::vector<float>{std::nanf("")}, std::vector<float>{9}}) {
        bool refused = false;
        try {
            packShapes(wrong, 3);
        } catch (const std::invalid_argument&) {
            refused = true;
        }
        CHECK(refused);
    }
}

void tints() {
    std::vector<uint32_t> colors(11, kNoTint);
    CHECK(packTints(colors).empty());
    colors[1] = 0x804020;
    colors[10] = 0;
    const auto data = packTints(colors);
    CHECK(data.size() == 2 + 2 * 3 && readTints(data, 11) == colors);
    CHECK(readTints(data, 3).empty() && readTints({}, 11).empty() && readTints(std::span(data).first(7), 11).empty());
}

// Sem Moving, o andar sai do movimento da própria entidade.
void gaitFromMovement() {
    const Rig rig = simpleRig();
    SceneAnimation animation([&](StringId) { return &rig; });
    World world;
    const Entity walker = world.create();
    world.add<Transform>(walker);
    world.add<Model>(walker);
    world.add<Gait>(walker, {.air = StringId("Air"), .walkSpeed = 2, .runSpeed = 6});
    const auto go = [&](Vec3 speed) {
        for (int i = 0; i < 60; ++i) {
            world.get<Transform>(walker).position += speed * (1.0f / 60);
            animation.update(world, 1.0f / 60);
        }
        return column(animation.nodes(walker)[0], 3).x;
    };
    CHECK(near(go({}), 0));
    CHECK(near(go({0, 0, 2}), 10, 0.05f));
    CHECK(near(go({6, 0, 0}), 20, 0.05f));
    CHECK(near(go({0, -9, 0}), 30, 0.05f));
    world.add<Moving>(walker, {.speed = 2}); // jogador: vale o que a engine informa
    CHECK(near(go({0, -9, 0}), 10, 0.05f));
}

} // namespace

int main() {
    matrices();
    reading();
    demoPerson();
    animator();
    attachments();
    library();
    missingParts();
    gazes();
    givenPose();
    posePrecision();
    posedSizes();
    shapes();
    tints();
    gaitFromMovement();
    return testResult();
}
