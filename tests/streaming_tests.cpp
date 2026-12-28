// O mundo carregado por partes, do arquivo até o que cada jogador vê.
#include "check.h"
#include "fake_network.h"

#include <engine/core/file.h>
#include <engine/scene/audience.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene/scene.h>
#include <engine/streaming/builder.h>
#include <engine/streaming/parts.h>
#include <session/client_session.h>
#include <session/server_session.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace eng;

namespace {

constexpr net::Address kServer{1, 100};

// Chão, caixa solta, moeda, muro e uma torre com uma bandeira. Quatro têm número de rede.
constexpr const char* kVillage = R"({"version": 1, "settings": {"fogDistance": 5}, "entities": [
    {"components": {"Transform": {"position": [0, 0.5, 0], "scale": [40, 1, 40]}, "Name": {"value": "Chao"}, "Body": {}}},
    {"networked": true, "components": {"Transform": {"position": [3, 1.6, 0]}, "Name": {"value": "Caixa"}, "Model": {}, "Body": {"motion": "dynamic"}}},
    {"networked": true, "components": {"Transform": {"position": [0, 2, 5]}, "Name": {"value": "Moeda"}, "Model": {}, "Spin": {"degreesPerSecond": [0, 90, 0]}}},
    {"components": {"Transform": {"position": [-5, 2, 0]}, "Name": {"value": "Muro"}, "Body": {}, "Spawn": {}}},
    {"networked": true, "components": {"Transform": {"position": [0, 3, -5]}, "Name": {"value": "Torre"}, "Model": {}},
     "children": [{"networked": true, "components": {"Transform": {"position": [0, 2, 0]}, "Name": {"value": "Bandeira"}, "Model": {}}}]}
]})";

Game testGame() {
    Game game{.root = {}, .name = "Teste", .scene = "main.json", .scenes = {
        {"main.json", R"({"version": 1, "entities": [
            {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [20, 1, 20]}, "Body": {}}},
            {"components": {"Transform": {"position": [0, 1.02, 0]}, "Spawn": {}}},
            {"networked": true, "components": {"Transform": {"position": [2, 5, 0]}, "Name": {"value": "Farol"}}},
            {"components": {"Transform": {"position": [100, 0, 0]}, "Name": {"value": "Norte"},
                            "Part": {"scene": "village.json", "size": [40, 20, 40], "distance": 30}}},
            {"components": {"Transform": {"position": [300, 0, 0], "rotation": [0, 90, 0]}, "Name": {"value": "Sul"},
                            "Part": {"scene": "village.json", "size": [40, 20, 40], "distance": 30, "remember": false}}}
        ]})"},
        {"village.json", kVillage}}};
    game.player = Json::parse(R"({"Transform": {"scale": [1, 2, 1]}, "Character": {}})");
    game.actions = {"jump"};
    return game;
}

Entity named(World& world, const char* name) {
    Entity result;
    world.each<const Name>([&](Entity entity, const Name& candidate) {
        if (candidate.value == StringId(name)) result = entity;
    });
    return result;
}

size_t count(World& world, const char* name) {
    size_t result = 0;
    world.each<const Name>([&](Entity, const Name& candidate) { result += candidate.value == StringId(name); });
    return result;
}

struct Match {
    FakeNetwork network;
    std::unique_ptr<FakeNetwork::Endpoint> serverIo = network.open(kServer);
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> clientIos;
    std::vector<std::unique_ptr<ClientSession>> clients;
    Game game;
    ServerSession server;

    explicit Match(Game source = testGame()) : game(std::move(source)), server(game, {.maxPlayers = 8}) { server.listen(*serverIo); }

    ClientSession& connect() {
        clientIos.push_back(network.open({2, static_cast<uint16_t>(clientIos.size())}));
        clients.push_back(std::make_unique<ClientSession>(game, *clientIos.back(), kServer, network.now));
        return *clients.back();
    }
    void step() {
        network.now += 1.0 / kTickRate;
        server.step(network.now);
        for (const auto& client : clients) {
            client->receive(network.now);
            client->step({});
            client->flush(network.now);
            client->present(network.now, 1);
        }
    }
    void run(double seconds) {
        for (const double end = network.now + seconds; network.now < end;) step();
    }
    // As partes são montadas em outra linha de execução, que não segue o relógio do teste.
    bool until(const std::function<bool()>& done, double seconds = 20) {
        for (const double end = network.now + seconds; network.now < end;) {
            step();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
        return false;
    }
    Entity person(const ClientSession& client) { // no servidor
        const uint32_t id = client.world().find<Networked>(client.player())->id;
        Entity result;
        server.world().each<const Networked>([&](Entity entity, const Networked& networked) {
            if (networked.id == id) result = entity;
        });
        return result;
    }
    void put(const ClientSession& client, Vec3 position) {
        const Entity entity = person(client);
        server.world().get<Transform>(entity).position = position;
        server.world().get<Motion>(entity) = {};
    }
};

void joiningWorlds() {
    World world;
    const Entity old = world.create();
    const Entity hole = world.create();
    const Entity last = world.create();
    world.add<Name>(old, {StringId("velho")});
    world.add<Name>(last, {StringId("fim")});
    world.destroy(hole);

    const Registry registry = createGameRegistry();
    Scene part = loadPart(registry, kVillage, {}, {.position = {10, 0, 0}, .rotation = fromEuler({0, 90, 0})}, 7);
    CHECK(part.networkedCount == 4);
    const std::vector<Entity> entities = adopt(world, std::move(part.world));
    CHECK(entities.size() == 6 && world.size() == 8);
    CHECK(entities[0].index == hole.index && entities[0] != hole && !world.alive(hole)); // o índice serve de novo; a referência antiga não
    CHECK(world.get<Name>(entities[1]).value == StringId("Caixa") && world.get<Name>(old).value == StringId("velho"));
    CHECK(world.get<Parent>(entities[5]).entity == entities[4]);
    CHECK(world.get<Networked>(entities[1]).id == 7 && world.get<Networked>(entities[5]).id == 10);
    CHECK(length(world.get<Transform>(entities[1]).position - Vec3{10, 1.6f, -3}) < 1e-4f); // girada com a parte
    CHECK(length(world.get<Transform>(entities[5]).position - Vec3{0, 2, 0}) < 1e-4f);      // em relação ao pai

    // O que se guarda de uma árvore serve para refazê-la.
    const Json tree = saveTree(registry, world, entities[4]);
    destroyTrees(world, entities);
    CHECK(world.size() == 2 && world.alive(old) && world.alive(last));
    const Entity again = loadTree(registry, tree, world);
    CHECK(treeOf(world, again).size() == 2 && saveTree(registry, world, again) == tree);
}

void planning() {
    const Registry registry = createGameRegistry();
    const Game game = testGame();
    PartFiles files(game.scenes, game.objects);
    const Scene scene = loadScene(registry, game.scenes.at("main.json"));
    const std::vector<PartPlan> parts = files.plan(scene);
    CHECK(parts.size() == 2 && parts[0].firstId == 2 && parts[0].count == 4 && parts[1].firstId == 6);
    CHECK(distanceTo(parts[0], {100, 5, 0}) == 0 && std::abs(distanceTo(parts[0], {70, 5, 0}) - 10) < 1e-4f);
    CHECK(std::abs(distanceTo(parts[0], {100, 23, 24}) - 5) < 1e-4f);

    const auto problem = [&](std::map<std::string, std::string> scenes) -> std::string {
        PartFiles tried(scenes, game.objects);
        try {
            tried.plan(loadScene(registry, scenes.at("main.json")));
        } catch (const std::runtime_error& error) {
            return error.what();
        }
        return {};
    };
    std::map<std::string, std::string> scenes = game.scenes;
    CHECK(problem(scenes).empty());
    scenes["village.json"] = scenes["main.json"];
    CHECK(problem(scenes).find("não pode ter outras dentro") != std::string::npos);
    scenes.erase("village.json");
    CHECK(problem(scenes).find("não existe scenes/village.json") != std::string::npos);
}

void building() {
    const Registry registry = createGameRegistry();
    const Game game = testGame();
    PartFiles files(game.scenes, game.objects);
    const std::vector<PartPlan> parts = files.plan(loadScene(registry, game.scenes.at("main.json")));
    PartBuilder builder(registry, game.scenes, game.objects, {.prepare = [](World& part) { part.create(); }, .describe = true});
    const auto wait = [&](size_t wanted) {
        std::vector<PartBuilder::Built> all;
        for (int i = 0; i < 5000 && all.size() < wanted; ++i) {
            for (PartBuilder::Built& built : builder.take()) all.push_back(std::move(built));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return all;
    };
    for (uint32_t i = 0; i < 20; ++i) builder.request({i, i + 100, parts[i % 2]});
    const auto built = wait(20);
    CHECK(built.size() == 20);
    for (uint32_t i = 0; i < built.size(); ++i) CHECK(built[i].part == i && built[i].serial == i + 100 && built[i].world.size() == 7 && built[i].fresh.size() == 7);

    builder.request({0, 1, parts[0]});
    builder.forget(); // a cena mudou
    builder.request({1, 2, parts[1]});
    const auto after = wait(1);
    CHECK(after.size() == 1 && after[0].serial == 2);
    PartPlan broken = parts[0];
    broken.file = "nada.json";
    CHECK(!builder.build({0, 0, broken}).error.empty());
}

void comingAndGoing() {
    Match match;
    match.network.loss = 0.1;
    match.network.latency = 0.03;
    match.network.jitter = 0.02;
    ClientSession& first = match.connect();
    ClientSession& second = match.connect();
    World& world = match.server.world();
    match.run(1);
    CHECK(first.joined() && second.joined());
    CHECK(count(world, "Caixa") == 0 && count(first.world(), "Muro") == 0); // ninguém perto

    // Chega perto: aparece no servidor e só para quem está perto.
    match.put(first, {60, 1, 0});
    CHECK(match.until([&] { return count(world, "Caixa") == 1 && count(first.world(), "Caixa") == 1; }));
    match.run(1);
    size_t spawns = 0;
    world.each<const Spawn>([&](Entity, const Spawn&) { ++spawns; });
    CHECK(spawns == 1); // só o da cena
    CHECK(count(first.world(), "Muro") == 1 && count(second.world(), "Muro") == 0 && count(second.world(), "Caixa") == 0);
    CHECK(std::abs(world.get<Transform>(named(world, "Caixa")).position.x - 103) < 0.1f);

    // O que muda nela chega a quem a tem.
    match.put(first, {100, 2.02f, 3});
    match.run(0.5);
    world.get<Model>(named(world, "Torre")).color = {9, 8, 7};
    world.destroy(named(world, "Moeda"));
    world.destroy(named(world, "Muro"));                           // só do servidor: não está na rede
    world.get<Transform>(named(world, "Caixa")).position = {110, 1.5f, 8};
    const Entity hat = world.create(); // criada durante a partida, presa a algo da parte
    world.add<Transform>(hat, {.position = {0, 1, 0}});
    world.add<Name>(hat, {StringId("Chapeu")});
    world.add<Networked>(hat);
    setParent(world, hat, named(world, "Torre"));
    match.run(1);
    CHECK((first.world().get<Model>(named(first.world(), "Torre")).color == Color8{9, 8, 7}));
    CHECK(count(first.world(), "Moeda") == 0 && count(first.world(), "Chapeu") == 1);
    CHECK(count(second.world(), "Chapeu") == 0); // sem a torre, não há onde pôr
    CHECK(std::abs(first.world().get<Transform>(named(first.world(), "Caixa")).position.x - 110) < 0.1f);

    // O segundo chega depois e a vê como está agora.
    match.put(second, {105, 2.02f, 10});
    CHECK(match.until([&] { return count(second.world(), "Chapeu") == 1; }));
    match.run(0.5);
    CHECK((second.world().get<Model>(named(second.world(), "Torre")).color == Color8{9, 8, 7}));
    CHECK(count(second.world(), "Moeda") == 0 && count(second.world(), "Bandeira") == 1);

    // Um sai e o outro fica.
    match.put(first, {0, 1.02f, 0});
    CHECK(match.until([&] { return count(first.world(), "Torre") == 0; }));
    CHECK(count(first.world(), "Chapeu") == 0 && count(first.world(), "Farol") == 1);
    match.run(4);
    CHECK(count(world, "Torre") == 1 && count(second.world(), "Torre") == 1);

    // Vazia, sai do servidor. Ao voltar, está como ficou.
    match.put(second, {0, 1.02f, 3});
    CHECK(match.until([&] { return count(world, "Torre") == 0; }));
    CHECK(count(second.world(), "Torre") == 0 && count(world, "Chao") == 0);
    match.run(1);
    match.put(first, {100, 2.02f, 3});
    CHECK(match.until([&] { return count(first.world(), "Torre") == 1; }));
    match.run(1);
    for (World* seen : {&world, &first.world()}) {
        CHECK((seen->get<Model>(named(*seen, "Torre")).color == Color8{9, 8, 7}));
        CHECK(count(*seen, "Moeda") == 0 && count(*seen, "Bandeira") == 1);
        CHECK(std::abs(seen->get<Transform>(named(*seen, "Caixa")).position.x - 110) < 0.1f);
    }
    CHECK(count(world, "Muro") == 0 && !first.closed() && !second.closed());
    CHECK(std::abs(first.world().get<Transform>(first.player()).position.y - 2.02f) < 0.1f); // tinha chão
}

// O mesmo arquivo em outro lugar é outra parte. Esta não lembra de nada.
void forgetful() {
    Match match;
    ClientSession& client = match.connect();
    World& world = match.server.world();
    match.run(0.5);
    match.put(client, {300, 2.02f, 3});
    match.step(); // foi levado para dentro dela: não espera
    CHECK(count(world, "Moeda") == 1);
    match.run(0.5);
    CHECK(count(client.world(), "Moeda") == 1);
    CHECK(length(world.get<Transform>(named(world, "Muro")).position - Vec3{300, 2, 5}) < 1e-3f);
    world.destroy(named(world, "Moeda"));
    match.put(client, {0, 1.02f, 0});
    CHECK(match.until([&] { return count(world, "Torre") == 0; }));
    match.put(client, {300, 2.02f, 3});
    match.run(0.5);
    CHECK(count(world, "Moeda") == 1 && count(client.world(), "Moeda") == 1);

    // Um script pode mantê-la ou proibi-la.
    WorldPart& part = world.get<WorldPart>(named(world, "Sul"));
    part.mode = StringId("always");
    match.put(client, {0, 1.02f, 0});
    match.run(5);
    CHECK(count(world, "Torre") == 1 && count(client.world(), "Torre") == 1);
    world.get<WorldPart>(named(world, "Sul")).mode = StringId("never"); // sai logo: outra pode ocupar o lugar dela
    match.run(0.5);
    CHECK(count(world, "Torre") == 0 && count(client.world(), "Torre") == 0);
}

// O que não é da parte, mas está no chão dela, espera por ela. O que é dela e se afastou com alguém não some.
void guestsAndStrays() {
    Match match;
    ClientSession& client = match.connect();
    World& world = match.server.world();
    match.run(0.5);
    match.put(client, {100, 2.02f, 3});
    match.run(0.5);
    const auto box = [&](const char* name, Vec3 at) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = at});
        world.add<Name>(entity, {StringId(name)});
        world.add<Model>(entity);
        world.add<Body>(entity, {.motion = StringId("dynamic")});
        world.add<Networked>(entity);
    };
    box("Visita", {92, 1.6f, 0});
    match.run(1);
    world.get<Transform>(named(world, "Caixa")).position = {5, 1, 0}; // levada até o começo
    match.put(client, {0, 1.02f, 0});
    match.run(6);
    CHECK(count(world, "Torre") == 1 && count(client.world(), "Caixa") == 1);
    world.get<Transform>(named(world, "Caixa")).position = {110, 1.6f, 0};
    CHECK(match.until([&] { return count(world, "Torre") == 0; }));
    CHECK(count(world, "Visita") == 0 && count(world, "Caixa") == 0);
    box("Tarde", {92, 3, 5}); // apareceu lá sem haver chão
    match.run(3);
    CHECK(count(world, "Tarde") == 0 && count(client.world(), "Tarde") == 0);
    match.put(client, {100, 2.02f, 3});
    match.run(1);
    for (const char* name : {"Visita", "Tarde", "Caixa"}) {
        CHECK(count(world, name) == 1 && count(client.world(), name) == 1);
        CHECK(world.get<Transform>(named(world, name)).position.y > 1.4f);
    }
}

// Um script escolhe quem tem cada parte, e quem não a tem também não pisa nela.
void chosen() {
    Match match;
    match.network.loss = 0.1;
    ClientSession& first = match.connect();
    ClientSession& second = match.connect();
    World& world = match.server.world();
    match.run(1);
    const Entity north = named(world, "Norte");
    world.get<WorldPart>(north).mode = StringId("always");
    world.add<Audience>(north, {{match.person(first)}, true});
    match.run(1);
    CHECK(count(world, "Torre") == 1 && count(first.world(), "Torre") == 1 && count(second.world(), "Torre") == 0);
    match.put(first, {100, 3, 10});
    match.put(second, {90, 3, 10});
    match.run(0.8);
    CHECK(std::abs(world.get<Transform>(match.person(first)).position.y - 2.02f) < 0.1f);
    CHECK(world.get<Transform>(match.person(second)).position.y < 0); // para ele, ali não há chão
    CHECK(second.world().get<Transform>(second.player()).position.y < 0);

    world.get<Audience>(north).people = {match.person(second)};
    match.put(second, {100, 3, 10});
    match.run(1);
    CHECK(count(first.world(), "Torre") == 0 && count(second.world(), "Torre") == 1 && count(world, "Torre") == 1);
    CHECK(std::abs(second.world().get<Transform>(second.player()).position.y - 2.02f) < 0.1f);
    world.get<Audience>(north).people.clear();
    match.put(second, {0, 1.02f, 0});
    match.run(5);
    CHECK(count(world, "Torre") == 0 && count(second.world(), "Torre") == 0);
    world.remove<Audience>(north); // de todos outra vez
    match.run(1);
    CHECK(count(first.world(), "Torre") == 1 && count(second.world(), "Torre") == 1);
}

// Entrar e sair sem parar, com a rede ruim, nunca deixa os dois lados diferentes.
void restless() {
    Match match;
    match.network.loss = 0.25;
    match.network.duplicate = 0.1;
    match.network.latency = 0.05;
    match.network.jitter = 0.08;
    ClientSession& client = match.connect();
    World& world = match.server.world();
    match.run(2);
    uint32_t steps = 0;
    for (int i = 0; i < 60; ++i) {
        match.put(client, i % 2 ? Vec3{0, 1.02f, 0} : Vec3{100, 2.02f, 3});
        for (int k = 0; k < 7 + i % 23; ++k) match.step();
        if (const Entity tower = named(world, "Torre"); world.alive(tower)) {
            world.get<Model>(tower).color = Color8::fromPacked(0xFF000000u | ++steps);
            if (i % 9 == 4) world.add<Material>(tower, {.glow = static_cast<float>(i)});
            if (i % 9 == 8) world.remove<Material>(tower);
        }
    }
    match.put(client, {100, 2.02f, 3});
    match.run(3);
    CHECK(!client.closed() && client.joined());
    World& seen = client.world();
    for (const char* name : {"Torre", "Caixa", "Moeda", "Bandeira", "Muro", "Chao"}) CHECK(count(world, name) == 1 && count(seen, name) == 1);
    const Entity official = named(world, "Torre"), shown = named(seen, "Torre");
    CHECK(world.get<Model>(official).color == seen.get<Model>(shown).color);
    CHECK(world.has<Material>(official) == seen.has<Material>(shown));
}

void scripts() {
    const std::filesystem::path root = "streaming_tests_game";
    std::filesystem::create_directories(root / "scripts");
    writeTextFile(root / "scripts" / "game.luau", R"(
function onPartLoad(part)
    local box = world.find("Caixa")
    world.create({Name = {value = "Entrou " .. part.name .. (if box then " com caixa" else "")}})
end
function onPartUnload(part)
    world.create({Name = {value = "Saiu " .. part.name .. (if world.find("Caixa") then " com caixa" else "")}})
end
)");
    Game game = testGame();
    game.root = root;
    game.script = "game.luau";
    {
        Match match(game);
        ClientSession& client = match.connect();
        World& world = match.server.world();
        match.run(0.5);
        match.put(client, {100, 2.02f, 3});
        match.run(0.5);
        CHECK(count(world, "Entrou Norte com caixa") == 1);
        match.put(client, {0, 1.02f, 0});
        CHECK(match.until([&] { return count(world, "Torre") == 0; }));
        CHECK(count(world, "Saiu Norte com caixa") == 1);
    }
    std::filesystem::remove_all(root);
}

// Trocar de cena com partes carregadas, e abrir uma com partes erradas.
void changingScenes() {
    Game game = testGame();
    game.scenes["other.json"] = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [100, 1.52, 0]}, "Spawn": {}}},
        {"components": {"Transform": {"position": [100, 0, 0]}, "Part": {"scene": "village.json", "size": [40, 20, 40]}}}]})";
    game.scenes["broken.json"] = R"({"version": 1, "entities": [{"components": {"Part": {"scene": "nada.json"}}}]})";
    Match match(game);
    ClientSession& client = match.connect();
    World& world = match.server.world();
    match.run(0.5);
    match.put(client, {100, 2.02f, 3});
    match.run(0.5);
    match.server.changeScene("broken.json");
    CHECK(match.server.sceneName() == "main.json");
    match.run(0.5);
    CHECK(count(client.world(), "Torre") == 1);
    match.server.changeScene("other.json");
    match.run(1);
    CHECK(!client.closed() && count(world, "Torre") == 1 && count(client.world(), "Torre") == 1 && count(client.world(), "Farol") == 0);
    const float height = client.world().get<Transform>(client.player()).position.y;
    CHECK(height > 1.9f && height < 2.2f);
}

} // namespace

int main() {
    joiningWorlds();
    planning();
    building();
    comingAndGoing();
    forgetful();
    guestsAndStrays();
    chosen();
    restless();
    scripts();
    changingScenes();
    return testResult();
}
