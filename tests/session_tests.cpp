#include "check.h"
#include "fake_network.h"

#include <engine/animation/pose_data.h>
#include <engine/core/file.h>
#include <engine/gui/library.h>
#include <engine/scene/audience.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene/scene.h>
#include <engine/scene_2d/components.h>
#include <session/client_session.h>
#include <session/host.h>
#include <session/trust.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eng;

namespace {

constexpr net::Address kServer{1, 100};

// Muitas entidades de rede, para a carga inicial não caber em um pacote.
Game testGame(int spinners) {
    std::string scene = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [400, 1, 400]}, "Body": {}}})";
    for (int i = 0; i < spinners; ++i)
        scene += std::format(R"(,{{"networked": true, "components": {{"Transform": {{"position": [{}, 0, 0]}},
                 "Model": {{}}, "Spin": {{"degreesPerSecond": [0, 90, 0]}}}}}})", i);
    for (int i = 0; i < 8; ++i)
        scene += std::format(R"(,{{"components": {{"Transform": {{"position": [{}, 1.02, 20]}}, "Spawn": {{}}}}}})", i * 2.5 - 8.75);
    Game game{.root = {}, .name = "Teste", .scene = "main.json", .scenes = {{"main.json", scene + "]}"}}};
    game.player = Json::parse(R"({"Transform": {"scale": [1, 2, 1]}, "Character": {"jumpSound": "sounds/jump.wav"}})");
    game.actions = {"jump"};
    return game;
}

struct Match {
    FakeNetwork network;
    std::unique_ptr<FakeNetwork::Endpoint> serverIo = network.open(kServer);
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> clientIos;
    std::vector<std::unique_ptr<ClientSession>> clients;
    Game game;
    ServerSession server;

    explicit Match(int spinners) : game(testGame(spinners)), server(game, {.maxPlayers = 8}) { server.listen(*serverIo); }

    ClientSession& connect() {
        clientIos.push_back(network.open({2, static_cast<uint16_t>(clientIos.size())}));
        clients.push_back(std::make_unique<ClientSession>(game, *clientIos.back(), kServer, network.now));
        return *clients.back();
    }
    void run(double seconds, PlayerInput input = {}) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server.step(network.now);
            for (const auto& client : clients) {
                client->receive(network.now);
                client->step(client == clients.front() ? input : PlayerInput{});
                client->flush(network.now);
                client->present(network.now, 1);
            }
        }
    }
    // Estado da mesma entidade nos dois lados.
    static Entity byId(World& world, uint32_t id) {
        Entity result;
        world.each<Networked>([&](Entity entity, const Networked& networked) {
            if (networked.id == id) result = entity;
        });
        return result;
    }
};

size_t networkedCount(World& world) {
    size_t count = 0;
    world.each<Networked>([&](Entity, const Networked&) { ++count; });
    return count;
}

void replication() {
    Match match(200);
    match.network.loss = 0.2;
    match.network.duplicate = 0.05;
    match.network.latency = 0.03;
    match.network.jitter = 0.04;
    ClientSession& first = match.connect();
    ClientSession& second = match.connect();
    match.run(3);
    CHECK(first.joined() && second.joined() && match.server.playerCount() == 2);
    CHECK(networkedCount(first.world()) == 202 && networkedCount(second.world()) == 202);

    // O personagem do primeiro anda e o segundo vê.
    match.run(2, {1, 0});
    match.run(2);
    const uint32_t id = first.world().get<Networked>(first.player()).id;
    const Transform official = match.server.world().get<Transform>(Match::byId(match.server.world(), id));
    const Transform own = first.world().get<Transform>(first.player());
    const Transform seen = second.world().get<Transform>(Match::byId(second.world(), id));
    CHECK(official.position.x > 5);
    CHECK(length(official.position - own.position) < 0.001f);  // previsão igual à conta oficial
    CHECK(length(official.position - seen.position) < 0.001f);

    // Mudança de componente e objeto criado durante a partida.
    World& world = match.server.world();
    const Entity target = Match::byId(world, 5);
    world.remove<Spin>(target);
    world.get<Model>(target).color = {1, 2, 3};
    const Entity created = world.create();
    world.add<Networked>(created);
    world.add<Name>(created, {StringId("novo")});
    match.run(2);
    CHECK((second.world().get<Model>(Match::byId(second.world(), 5)).color == Color8{1, 2, 3}));
    CHECK(!second.world().has<Spin>(Match::byId(second.world(), 5)));
    const uint32_t createdId = world.get<Networked>(created).id;
    CHECK(second.world().alive(Match::byId(second.world(), createdId)));

    // Destruir vale para quem está e para quem entra depois.
    world.destroy(created);
    world.destroy(target);
    match.run(2);
    ClientSession& third = match.connect();
    match.run(3);
    for (ClientSession* client : {&first, &second, &third}) {
        CHECK(client->joined() && networkedCount(client->world()) == 202); // 199 + 3 jogadores
        CHECK(!client->world().alive(Match::byId(client->world(), 5)));
        CHECK(!client->world().alive(Match::byId(client->world(), createdId)));
    }

    // Quem sai desaparece para os outros.
    match.clients.pop_back();
    match.run(2);
    CHECK(match.server.playerCount() == 2 && networkedCount(first.world()) == 201);
}

// Previsão: o personagem responde no mesmo passo, mesmo com 200 ms de atraso, e sem
// voltar para trás quando chega a posição oficial.
void prediction() {
    Match match(1);
    match.network.latency = 0.1;
    ClientSession& client = match.connect();
    match.run(2);
    CHECK(client.joined());
    float last = client.world().get<Transform>(client.player()).position.x;
    bool immediate = true;
    for (int i = 0; i < 60; ++i) {
        match.run(0.5 / kTickRate, {1, 0});
        const float x = client.world().get<Transform>(client.player()).position.x;
        immediate &= std::abs(x - last - 10.0f / kTickRate) < 0.001f;
        last = x;
    }
    CHECK(immediate);
}

// Quem está parado e começa a andar não pode deslizar durante a pausa inteira, e o
// movimento visto pelos outros deve ser contínuo.
void smoothness() {
    Match match(1);
    match.network.latency = 0.05;
    ClientSession& mover = match.connect();
    ClientSession& watcher = match.connect();
    match.run(4);
    const uint32_t id = mover.world().get<Networked>(mover.player()).id;
    const auto seenX = [&] { return watcher.world().get<Transform>(Match::byId(watcher.world(), id)).position.x; };
    float last = seenX();
    float largest = 0;
    bool forward = true;
    for (int i = 0; i < 90; ++i) {
        match.run(0.5 / kTickRate, {1, 0});
        const float x = seenX();
        largest = std::max(largest, x - last);
        forward &= x >= last - 1e-4f;
        last = x;
    }
    CHECK(forward && largest < 2 * 10.0f / kTickRate);
}

// A pose dada por um script passa de uma à outra aos poucos, no mesmo relógio do lugar; com cut, de uma vez.
void posing() {
    Match match(3);
    match.network.latency = 0.05;
    ClientSession& client = match.connect();
    match.run(3);
    World& world = match.server.world();
    const Entity official = Match::byId(world, 2);
    const float homeX = world.get<Transform>(official).position.x;
    const auto pose = [&](float x, bool cut = false) { // um modelo de uma parte só, que anda em X com a entidade
        ScriptPose* worn = world.find<ScriptPose>(official);
        if (!worn) worn = &world.add<ScriptPose>(official);
        worn->parts = Blob(packPose(std::vector<float>{0, 0, 0, 1, x, 0, 0}, 1));
        if (cut) ++worn->cut;
        world.get<Transform>(official).position.x = homeX + x;
    };
    Rig rig;
    rig.nodes = {{StringId("Body"), -1, {}}};
    const auto seen = [&] {
        const ScriptPose* worn = client.world().find<ScriptPose>(Match::byId(client.world(), 2));
        std::vector<Mat3x4> nodes;
        return worn && placePose(rig, worn->parts.bytes(), false, nodes, worn->before.bytes(), worn->mix) ? column(nodes[0], 3).x : -1.0f;
    };
    CHECK(seen() == -1);
    pose(0);
    match.run(1);
    CHECK(seen() == 0);
    float last = 0, largest = 0, apart = 0;
    for (int i = 1; i <= 60; ++i) { // 3 m/s, com uma pose nova a cada dois passos
        if (i % 2 == 0) pose(static_cast<float>(i) * 0.05f);
        match.run(0.5 / kTickRate);
        const float now = seen();
        largest = std::max(largest, now - last);
        apart = std::max(apart, std::abs(client.world().get<Transform>(Match::byId(client.world(), 2)).position.x - homeX - now));
        last = now;
    }
    CHECK(last > 2 && largest < 0.08f && apart < 0.001f);
    match.run(1);
    CHECK(std::abs(seen() - 3) < 0.001f);

    bool between = false;
    pose(50, true);
    for (int i = 0; i < 40; ++i) {
        match.run(0.5 / kTickRate);
        between |= seen() > 3.01f && seen() < 49.99f;
    }
    CHECK(!between && std::abs(seen() - 50) < 0.001f);
    world.remove<ScriptPose>(official);
    match.run(1);
    CHECK(seen() == -1);
}

// O peso das formas também anda aos poucos, com o que o servidor mandou antes; com cut, de uma vez.
void shaping() {
    Match match(3);
    match.network.latency = 0.05;
    ClientSession& client = match.connect();
    match.run(3);
    World& world = match.server.world();
    const Entity official = Match::byId(world, 2);
    Rig rig;
    rig.shapes = {{StringId("Smile"), 0.125f}};
    const auto smile = [&](float weight, bool cut = false) {
        ScriptShapes* worn = world.find<ScriptShapes>(official);
        if (!worn) worn = &world.add<ScriptShapes>(official);
        worn->weights = Blob(packShapes(std::vector<float>{weight}, 1));
        if (cut) ++worn->cut;
    };
    const auto seen = [&] {
        const ScriptShapes* worn = client.world().find<ScriptShapes>(Match::byId(client.world(), 2));
        std::vector<float> weights(1);
        if (worn) readShapes(rig, worn->weights.bytes(), weights, worn->before.bytes(), worn->mix);
        else readShapes(rig, {}, weights);
        return weights[0];
    };
    CHECK(seen() == 0.125f);
    smile(0);
    world.add<ScriptTints>(official, {Blob(packTints(std::vector<uint32_t>{0x804020}))});
    match.run(1);
    CHECK(seen() == 0);
    const ScriptTints* tints = client.world().find<ScriptTints>(Match::byId(client.world(), 2));
    CHECK(tints && (readTints(tints->colors.bytes(), 1) == std::vector<uint32_t>{0x804020}));
    float last = 0, largest = 0;
    for (int i = 1; i <= 60; ++i) {
        if (i % 2 == 0) smile(static_cast<float>(i) / 60);
        match.run(0.5 / kTickRate);
        largest = std::max(largest, seen() - last);
        last = seen();
    }
    match.run(1);
    CHECK(largest > 0 && largest < 0.03f && seen() == 1);
    bool between = false;
    smile(3, true);
    for (int i = 0; i < 40; ++i) {
        match.run(0.5 / kTickRate);
        between |= seen() > 1.01f && seen() < 2.99f;
    }
    CHECK(!between && seen() == 3);
    world.remove<ScriptShapes>(official);
    match.run(1);
    CHECK(seen() == 0.125f);
}

// Quem muda de lugar de uma vez não aparece no meio do caminho, e depois anda sem trancos a partir de lá.
void teleporting() {
    Match match(3);
    match.network.latency = 0.05;
    match.network.loss = 0.1;
    ClientSession& client = match.connect();
    match.run(3);
    World& world = match.server.world();
    const Entity official = Match::byId(world, 2);
    const auto seen = [&] { return client.world().get<Transform>(Match::byId(client.world(), 2)).position; };
    const auto leap = [&](Vec3 to) {
        world.get<Transform>(official).position = to;
        if (Leap* done = world.find<Leap>(official)) ++done->count;
        else world.add<Leap>(official, {1});
    };
    const Vec3 home = seen();
    bool between = false;
    for (const Vec3 to : {home + Vec3{20, 0, 0}, home + Vec3{0, 0, 20}}) {
        const Vec3 from = seen();
        leap(to);
        for (int i = 0; i < 40; ++i) {
            match.run(0.5 / kTickRate);
            between |= length(seen() - from) > 0.01f && length(seen() - to) > 0.01f;
        }
        CHECK(length(seen() - to) < 0.01f);
    }
    CHECK(!between);

    leap(home); // e logo em seguida começa a andar
    float largest = 0;
    bool arrived = false;
    for (int i = 0; i < 120; ++i) {
        const Vec3 before = seen();
        if (i % 2 == 0) world.get<Transform>(official).position.x += 0.05f;
        match.run(1.0 / kTickRate);
        if (arrived) largest = std::max(largest, length(seen() - before));
        arrived |= length(seen() - home) < 5;
    }
    CHECK(arrived && largest > 0.01f && largest < 0.4f);

    // O próprio jogador também: sem o salto, a imagem iria até lá aos poucos.
    const Entity own = Match::byId(world, client.world().get<Networked>(client.player()).id);
    const auto shown = [&] { return client.world().get<Transform>(client.player()).position; };
    for (const bool leaps : {false, true}) {
        const Vec3 from = shown();
        world.get<Transform>(own).position.x += 2;
        if (leaps) world.add<Leap>(own, {1});
        bool halfway = false;
        for (int i = 0; i < 60; ++i) {
            match.run(0.5 / kTickRate);
            const float gone = shown().x - from.x;
            halfway |= gone > 0.1f && gone < 1.9f;
        }
        CHECK(halfway != leaps && std::abs(shown().x - from.x - 2) < 0.05f);
    }
}

// Um cliente adulterado que manda comandos demais não corre mais que os outros.
void speedLimit() {
    Match match(1);
    ClientSession& client = match.connect();
    match.run(2);
    const uint32_t id = client.world().get<Networked>(client.player()).id;
    const auto officialX = [&] {
        return match.server.world().get<Transform>(Match::byId(match.server.world(), id)).position.x;
    };
    const float start = officialX();
    for (int i = 0; i < 120; ++i) {
        for (int extra = 0; extra < 4; ++extra) client.step({1, 0});
        match.run(0.5 / kTickRate, {1, 0});
    }
    CHECK(officialX() - start <= 10.0f * 2 + 10.0f * 0.5f + 0.5f); // 2 s e meio segundo de tolerância
}

// Pulo previsto na hora, ouvido por todos, e sem divergir do servidor.
void jumping() {
    Match match(1);
    match.network.latency = 0.08;
    match.network.loss = 0.1;
    ClientSession& client = match.connect();
    ClientSession& other = match.connect();
    match.run(2);
    const auto height = [&] { return client.world().get<Transform>(client.player()).position.y; };
    const float ground = height();
    client.takeSounds();
    match.run(1.5 / kTickRate, {0, 0, 1});
    CHECK(height() > ground + 0.1f); // antes de o servidor saber
    int own = 0, heard = 0;
    float top = 0;
    for (int i = 0; i < 90; ++i) {
        match.run(0.5 / kTickRate);
        top = std::max(top, height());
        for (const SoundEvent& sound : client.takeSounds()) own += sound.asset == StringId("sounds/jump.wav");
        for (const SoundEvent& sound : other.takeSounds()) heard += sound.asset == StringId("sounds/jump.wav");
    }
    CHECK(own == 1 && heard <= 1); // o servidor não repete o som a quem pulou
    CHECK(top > ground + 1.7f && top < ground + 2.2f);
    const uint32_t id = client.world().get<Networked>(client.player()).id;
    match.run(1);
    CHECK(length(match.server.world().get<Transform>(Match::byId(match.server.world(), id)).position -
                 client.world().get<Transform>(client.player()).position) < 0.001f);
}

// Corpos soltos: todos veem a mesma posição, param de gastar rede ao parar, e o que
// cai do mundo some para todos.
void looseBodies() {
    Match match(1);
    match.network.loss = 0.1;
    ClientSession& client = match.connect();
    match.run(1);
    World& world = match.server.world();
    const auto drop = [&](Vec3 position) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position});
        Body body;
        body.motion = StringId("dynamic");
        world.add<Body>(entity, body);
        world.add<Networked>(entity);
        return entity;
    };
    const Entity box = drop({5, 4, 20});
    const Entity lost = drop({1000, 0, 0});
    match.run(4);
    const Entity seen = Match::byId(client.world(), world.get<Networked>(box).id);
    CHECK(client.world().alive(seen));
    CHECK(std::abs(world.get<Transform>(box).position.y - 0.5f) < 0.05f);
    CHECK(length(client.world().get<Transform>(seen).position - world.get<Transform>(box).position) < 0.001f);
    CHECK(!world.alive(lost));
    CHECK(networkedCount(client.world()) == networkedCount(world));
    CHECK(match.server.physics().activeCount() == 0);
}

// Quem para de mandar comandos no meio do pulo cai mesmo assim; quem cai do mundo renasce.
void silentClient() {
    Match match(1);
    ClientSession& client = match.connect();
    match.run(2);
    const uint32_t id = client.world().get<Networked>(client.player()).id;
    Transform& official = match.server.world().get<Transform>(Match::byId(match.server.world(), id));
    match.run(10.5 / kTickRate, {0, 0, 1});
    CHECK(official.position.y > 1.5f);
    for (int i = 0; i < 150; ++i) {
        match.network.now += 1.0 / kTickRate;
        client.receive(match.network.now);
        client.flush(match.network.now); // vivo, mas sem step()
        match.server.step(match.network.now);
    }
    CHECK(official.position.y < 1.1f);
    official.position = {1000, -39, 0};
    match.run(2);
    CHECK(official.position.y > 0.9f && std::abs(official.position.x) < 20);
    CHECK(length(client.world().get<Transform>(client.player()).position - official.position) < 0.001f);
}

// Um computador lento passa muito tempo calado enquanto carrega: não é uma queda. Depois, o prazo é o de sempre.
void slowComputer() {
    Match match(1);
    ClientSession& client = match.connect();
    const auto alone = [&](double seconds) { // o servidor continua, e o cliente está preso em um quadro
        for (const double end = match.network.now + seconds; match.network.now < end;) {
            match.network.now += 1.0 / kTickRate;
            match.server.step(match.network.now);
        }
    };
    for (int i = 0; i < 300 && match.server.playerCount() == 0; ++i) match.run(1.0 / kTickRate);
    match.run(1);
    CHECK(client.joined());
    match.server.changeScene("main.json"); // tudo de novo
    alone(15);
    match.run(1);
    CHECK(client.joined() && !client.closed() && match.server.playerCount() == 1);
    alone(15);
    CHECK(match.server.playerCount() == 0);
}

void differentScene() {
    Match match(1);
    Game other = testGame(2);
    const auto io = match.network.open({7, 7});
    ClientSession client(other, *io, kServer, 0);
    for (int i = 0; i < 60; ++i) {
        match.run(0.5 / kTickRate);
        client.receive(match.network.now);
        client.flush(match.network.now);
    }
    CHECK(client.closed() && client.closeReason().find("cena") != std::string::npos);
    CHECK(match.server.playerCount() == 0);
}

std::optional<Entity> named(World& world, const char* text) {
    std::optional<Entity> result;
    world.each<const Name>([&](Entity entity, const Name& name) {
        if (name.value == StringId(text)) result = entity;
    });
    return result;
}

// A demonstração inteira: cor dada pelo script, bola jogada, moeda e trampolim.
void demoScripts() {
    const Game game = loadGame(DEMO_GAME);
    Host host(game, {});
    ClientSession client(game, host.connectLocal(), net::LoopbackIo::kPeer, 0);
    double now = 0;
    const auto run = [&](int steps, PlayerInput input = {}) {
        for (int i = 0; i < steps; ++i) {
            now += 1.0 / kTickRate;
            host.update(now);
            client.receive(now);
            client.step(input);
            client.flush(now);
            client.present(now, 1);
        }
    };
    run(60);
    CHECK(client.joined());
    CHECK((client.world().get<Model>(client.player()).color == Color8{13, 105, 172}));
    const size_t before = networkedCount(client.world());
    run(10, {0, 0, game.actionMask("throw")}); // segurar vale uma vez
    run(20);
    CHECK(networkedCount(client.world()) == before + 1);

    World& world = host.session().world();
    Entity player;
    world.each<Controls>([&](Entity entity, Controls&) { player = entity; });
    world.get<Transform>(player).position = {-16, 1.5f, 8};
    float top = 0;
    for (int i = 0; i < 60; ++i) {
        run(1);
        top = std::max(top, client.world().get<Transform>(client.player()).position.y);
    }
    CHECK(top > 8);

    const auto models = [&] {
        size_t count = 0;
        client.world().each<const Model, const Spin>([&](Entity, const Model&, const Spin&) { ++count; });
        return count;
    };
    const size_t coins = models();
    client.takeSounds();
    world.get<Transform>(player).position = {-7.5f, 1.02f, 24};
    run(60);
    CHECK(models() == coins - 1);
    size_t heard = 0;
    for (const SoundEvent& sound : client.takeSounds()) heard += sound.asset == StringId("sounds/coin.wav");
    CHECK(heard == 1);
    world.get<Transform>(player).position = {0, 1.02f, 30};
    run(330);
    CHECK(models() == coins);

    // A Duda acha o caminho até o jogador, de fora do castelo para dentro.
    const Entity friendly = *named(world, "Duda");
    CHECK(length(world.get<Transform>(friendly).position - world.get<Transform>(player).position) < 4.6f);
    world.get<Transform>(player).position = {-7, 1.52f, 3};
    world.get<Transform>(friendly).position = {-17, 1.02f, 3}; // o muro fica entre os dois
    run(420);
    CHECK(length(world.get<Transform>(friendly).position - world.get<Transform>(player).position) < 4.6f);
    CHECK(world.get<Transform>(friendly).position.x > -10);
}

// O menu da demonstração, com perda de pacotes: abrir, mudar o nome, trocar a câmera.
void demoScreens() {
    FakeNetwork network;
    network.loss = 0.2;
    network.latency = 0.03;
    const auto serverIo = network.open(kServer);
    const auto clientIo = network.open({2, 1});
    const Game game = loadGame(DEMO_GAME);
    const GuiLibrary library(game.root / "ui");
    ServerSession server(game, {.maxPlayers = 4});
    server.listen(*serverIo);
    ClientSession client(game, *clientIo, kServer, 0);
    const auto run = [&](double seconds, PlayerInput input = {}) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server.step(network.now);
            client.receive(network.now);
            client.step(input, {.look = {1, 0, 0}, .eye = {1, 2, 3}, .pointer = {0, -5, 0}, .loading = true});
            client.flush(network.now);
        }
    };
    const auto shown = [&](const char* name) { return client.gui().shown(*library.find(name)); };
    const auto text = [&](const char* name) { return client.gui().values.at(name); };
    run(2);
    CHECK(client.joined() && shown("hud") && !shown("menu") && text("coins") == Json(0));
    CHECK(text("players").items().size() == 1 && text("players").at(size_t{0}).at("name") == Json("Jogador 1"));
    server.world().each<const Controls>([](Entity, const Controls& controls) {
        CHECK(controls.look.x == 1 && controls.eye.y == 2 && controls.pointer.y == -1 && controls.loading);
    });

    client.click({"menu", GuiClick::kBack, "close", Json::object()}); // a tela está fechada
    run(1.0 / 6, {0, 0, game.actionMask("menu")});
    run(1);
    CHECK(shown("menu"));

    const auto find = [&](std::string_view action) {
        GuiClick click{"menu", 0, std::string(action), Json::object()};
        for (uint16_t i = 0; i < 40; ++i)
            if (click.element = i; possibleClick(click, library, client.gui())) return click;
        return GuiClick{};
    };
    GuiClick rename = find("rename");
    CHECK(rename.element != 0);
    rename.fields.set("name", "Zé");
    client.click(rename);
    client.click({"menu", rename.element, "camera first", Json::object()}); // ação de outro botão
    run(1);
    CHECK(text("name") == Json("Zé") && text("players").at(size_t{0}).at("name") == Json("Zé"));
    CHECK(client.world().get<Label>(client.player()).text == StringId("Zé") && shown("menu"));
    CHECK(client.world().get<CameraRig>(client.player()).mode == StringId("follow"));
    client.click(find("camera first"));
    run(1);
    CHECK(client.world().get<CameraRig>(client.player()).mode == StringId("first") && !shown("menu"));
}

// Andar, ação e objeto na mão, como os outros jogadores veem; e o que sobra quando alguém sai.
void characters() {
    FakeNetwork network;
    network.latency = 0.03;
    const auto serverIo = network.open(kServer);
    const auto firstIo = network.open({2, 1});
    const auto secondIo = network.open({3, 1});
    const Game game = loadGame(DEMO_GAME);
    ServerSession server(game, {.maxPlayers = 4});
    server.listen(*serverIo);
    std::optional<ClientSession> first(std::in_place, game, *firstIo, kServer, 0);
    ClientSession second(game, *secondIo, kServer, 0);
    const auto run = [&](double seconds, PlayerInput input = {}) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server.step(network.now);
            for (ClientSession* client : {first ? &*first : nullptr, &second}) {
                if (!client) continue;
                client->receive(network.now);
                client->step(client == &second ? PlayerInput{} : input);
                client->flush(network.now);
                client->present(network.now, 1);
            }
        }
    };
    run(1.5);
    CHECK(first->joined() && second.joined());
    const uint32_t id = first->world().get<Networked>(first->player()).id;
    const auto seen = [&] { // o primeiro, na tela do segundo
        Entity found;
        second.world().each<const Networked>([&](Entity entity, const Networked& networked) {
            if (networked.id == id) found = entity;
        });
        return found;
    };
    CHECK(second.world().get<Moving>(seen()).speed == 0 && second.world().get<Moving>(seen()).grounded);
    run(0.1, {1, 0, 0});
    CHECK(first->world().get<Moving>(first->player()).speed > 5); // sem esperar o servidor
    run(0.4, {1, 0, 0});
    CHECK(second.world().get<Moving>(seen()).speed == second.world().get<Character>(seen()).speed);
    run(0.1, {0, 0, game.actionMask("throw")});
    run(0.5);
    CHECK(second.world().get<Animation>(seen()).action == StringId("Throw") && second.world().get<Animation>(seen()).times == 1);

    // Uma moeda dá a coroa, presa à cabeça.
    Entity coin;
    server.world().each<const Name>([&](Entity entity, const Name& name) {
        if (name.value == StringId("Moeda")) coin = entity;
    });
    Entity player;
    server.world().each<const Networked, const Player>([&](Entity entity, const Networked& networked, const Player&) {
        if (networked.id == id) player = entity;
    });
    server.world().get<Transform>(player).position = server.world().get<Transform>(coin).position;
    run(1);
    const auto crowns = [&] {
        int count = 0;
        second.world().each<const Attachment, const Networked>([&](Entity, const Attachment& attachment, const Networked&) {
            count += attachment.bone == StringId("Head") && attachment.owner == seen() && attachment.target == id;
        });
        return count;
    };
    CHECK(crowns() == 1);
    first.reset();
    run(12); // o servidor percebe a ausência
    CHECK(server.playerCount() == 1);
    int left = 0;
    second.world().each<const Attachment, const Networked>([&](Entity, const Attachment&, const Networked&) { ++left; });
    CHECK(left == 0);
}

// O progresso de uma pessoa volta com ela, mesmo em outra partida; e duas janelas não se misturam.
void progress() {
    const std::filesystem::path folder = "session_tests_files";
    std::filesystem::remove_all(folder);
    const crypto::KeyPair identity = loadKey(folder / "player.key");
    CHECK(loadKey(folder / "player.key").secret == identity.secret);
    const Game game = loadGame(DEMO_GAME);
    CHECK(game.id == "demo" && game.multiplayer);

    FakeNetwork network;
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> wires;
    std::optional<ServerSession> server;
    std::vector<std::unique_ptr<ClientSession>> clients;
    uint16_t port = 0;
    const auto openServer = [&] {
        wires.push_back(network.open(kServer));
        server.emplace(game, ServerOptions{.saves = folder / "save"});
        server->listen(*wires.back());
    };
    const auto connect = [&](const std::optional<crypto::KeyPair>& who) {
        wires.push_back(network.open({2, ++port}));
        clients.push_back(std::make_unique<ClientSession>(game, *wires.back(), kServer, network.now, JoinOptions{.identity = who}));
    };
    const auto run = [&](double seconds) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server->step(network.now);
            for (const auto& client : clients) {
                client->receive(network.now);
                client->step({});
                client->flush(network.now);
            }
        }
    };
    const auto coins = [](ClientSession& client) { return client.gui().values.at("coins").number(); };
    const auto giveCoin = [&](uint32_t number) {
        Entity coin;
        server->world().each<const Name, const Model>([&](Entity entity, const Name& name, const Model&) {
            if (name.value == StringId("Moeda")) coin = entity;
        });
        server->world().each<const Player, Transform>([&](Entity, const Player& player, Transform& transform) {
            if (player.number == number) transform.position = server->world().get<Transform>(coin).position;
        });
        run(0.5);
    };

    openServer();
    connect(identity);
    run(1);
    CHECK(clients[0]->joined() && coins(*clients[0]) == 0);
    giveCoin(1);
    CHECK(coins(*clients[0]) == 1);

    connect(identity); // segunda janela, com a primeira em jogo
    run(1);
    CHECK(server->playerCount() == 2 && coins(*clients[1]) == 0 && coins(*clients[0]) == 1);
    connect({}); // sem identidade: joga, mas nada fica guardado
    run(1);
    CHECK(server->playerCount() == 3 && coins(*clients[2]) == 0);

    const std::unique_ptr<ClientSession> lost = std::move(clients.front()); // caiu sem avisar, e volta
    clients.erase(clients.begin()); // antes de o servidor desistir dela
    run(1);
    CHECK(server->playerCount() == 3);
    connect(identity);
    run(1);
    CHECK(server->playerCount() == 3 && coins(*clients.back()) == 1);

    server->close(); // outro dia
    clients.clear();
    openServer();
    connect(identity);
    run(1);
    CHECK(coins(*clients[0]) == 1);
    size_t files = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(folder / "save" / "players")) ++files;
    const std::string code = crypto::fingerprint(identity.shared);
    for (const auto& entry : std::filesystem::directory_iterator(folder / "save" / "players"))
        files -= entry.path().filename().string().starts_with(code);
    CHECK(files == 0); // só dela: as duas janelas e as cópias anteriores
    server.reset();
    std::filesystem::remove_all(folder);
}

// Banir por código ou endereço vale na hora; e o arquivo é relido com a partida aberta.
void banning() {
    const std::filesystem::path folder = "session_tests_ban";
    std::filesystem::remove_all(folder);
    const Game game = loadGame(DEMO_GAME);
    Host host(game, {.password = "abre", .online = true, .address = {net::kLocalIp, 0}, .discoveryPort = 0, .saves = folder});
    const net::Address place{net::kLocalIp, host.port()};
    const crypto::KeyPair person = crypto::makeKeyPair();
    double now = 0;
    const auto join = [&](net::UdpSocket& socket, const JoinOptions& options) {
        return std::make_unique<ClientSession>(game, socket, place, now, options);
    };
    const auto run = [&](std::initializer_list<ClientSession*> clients) {
        for (int i = 0; i < 90; ++i) {
            now += 1.0 / kTickRate;
            host.update(now);
            for (ClientSession* client : clients) {
                client->receive(now);
                client->step({});
                client->flush(now);
            }
        }
    };
    net::UdpSocket a({net::kLocalIp, 0}), b({net::kLocalIp, 0});
    const auto client = join(a, {.identity = person, .password = "abre", .expectedServer = host.fingerprint()});
    const auto wrong = join(b, {.password = "fecha"});
    run({client.get(), wrong.get()});
    CHECK(client->joined() && client->serverFingerprint() == host.fingerprint());
    CHECK(wrong->closed() && wrong->problem() == net::Client::Problem::Password);

    writeTextFile(folder / "banned.txt", "# lista\n" + crypto::fingerprint(person.shared) + "  # motivo\n");
    run({client.get()});
    CHECK(client->closed() && host.session().playerCount() == 0);
    const auto again = join(a, {.identity = person, .password = "abre"});
    const auto friendly = join(b, {.password = "abre"});
    run({again.get(), friendly.get()});
    CHECK(again->closed() && friendly->joined());
    writeTextFile(folder / "banned.txt", "127.0.0.1");
    std::filesystem::last_write_time(folder / "banned.txt", std::filesystem::file_time_type::clock::now() + std::chrono::seconds(5));
    run({friendly.get()});
    CHECK(friendly->closed() && host.session().playerCount() == 0);

    host.session().close();
    const std::string before = host.fingerprint();
    CHECK(Host(game, {.online = true, .address = {net::kLocalIp, 0}, .discoveryPort = 0, .saves = folder}).fingerprint() == before);
    std::filesystem::remove_all(folder);
}

// Quem entra na internet reconhece o servidor da segunda vez em diante.
void knownServers() {
    const std::filesystem::path folder = "session_tests_known";
    std::filesystem::remove_all(folder);
    const KnownServers known(folder / "known_servers.json");
    const std::string a(32, 'a'), b(32, 'b');
    ServerPlace place = known.find("8.8.8.8");
    CHECK(place.name == "8.8.8.8:27600" && place.expected.empty());
    known.remember(place, a);
    CHECK(known.find("8.8.8.8:27600").expected == a && known.find("8.8.8.8:27601").expected.empty());
    place = known.find("8.8.8.8#" + b);
    CHECK(place.expected == b && place.pinned && place.address.port == kGamePort);
    known.forget(place);
    CHECK(known.find("8.8.8.8").expected.empty());
    known.remember(known.find("192.168.0.9"), a); // em casa o endereço muda de dono
    CHECK(known.find("192.168.0.9").expected.empty());
    CHECK(throws<std::runtime_error>([&] { known.find("8.8.8.8#curto"); }));
    writeTextFile(folder / "known_servers.json", "[1");
    CHECK(known.find("8.8.8.8").expected.empty());

    writeTextFile(folder / "player.key", "estragado");
    const crypto::KeyPair fresh = loadKey(folder / "player.key");
    CHECK(loadKey(folder / "player.key").secret == fresh.secret);
    CHECK(readTextFile(folder / "player.key.old") == "estragado");
    std::filesystem::remove_all(folder);
}

// Um cliente adulterado, já conectado, manda qualquer coisa: a partida continua para os outros.
void hostileClient() {
    Match match(1);
    ClientSession& person = match.connect();
    const auto io = match.network.open({7, 7});
    net::Client evil(*io, kServer, {.protocol = protocolHash(createGameRegistry())}, match.network.now);
    const auto idleIo = match.network.open({8, 8});
    net::Client idle(*idleIo, kServer, {.protocol = protocolHash(createGameRegistry())}, match.network.now);
    std::mt19937 random(4);
    size_t most = 0;
    for (int step = 0; step < 32 * static_cast<int>(kTickRate); ++step) {
        match.network.now += 1.0 / kTickRate;
        if (evil.state() == net::Client::State::Connected)
            for (int i = 0; i < 5; ++i) {
                std::vector<std::byte> message(random() % 200);
                for (std::byte& value : message) value = static_cast<std::byte>(random());
                if (!message.empty()) message[0] = static_cast<std::byte>(random() % 10);
                if (i % 2) evil.connection().sendReliable(message);
                else evil.connection().sendUnreliable(message);
            }
        match.server.step(match.network.now);
        person.receive(match.network.now);
        person.step({});
        person.flush(match.network.now);
        for (net::Client* client : {&evil, &idle}) {
            client->receive(match.network.now);
            client->flush(match.network.now);
        }
        most = std::max<size_t>(most, match.server.playerCount());
    }
    CHECK(person.joined() && !person.closed() && most <= 2);
    CHECK(idle.state() == net::Client::State::Closed); // conectou e nunca entrou: perde a vaga
}

// Vira aos poucos para onde anda, pelo lado mais curto.
void turning() {
    World world;
    PhysicsWorld physics(world, PhysicsWorld::Mode::Simulate);
    const Entity self = world.create();
    Transform transform{.position = {0, 5, 0}, .rotation = fromEuler({0, 170, 0})};
    Motion motion;
    const Character character{.turnSpeed = 600}; // 10 graus por passo
    const auto step = [&] { movePlayer(physics, self, character, transform, motion, {0.1f, 1, 0}, false); };
    step(); // o destino é cerca de -174: passa por 180
    CHECK(rotate(transform.rotation, {0, 0, -1}).z > 0.99f);
    for (int i = 0; i < 5; ++i) step();
    const Vec3 forward = rotate(transform.rotation, {0, 0, -1});
    CHECK(std::abs(forward.x / forward.z - 0.1f) < 1e-3f);

    const Character still{.speed = 0}; // parada, como ao mirar: quem gira é o script
    const Vec3 place = transform.position;
    movePlayer(physics, self, still, transform, motion, {1, 0, 0}, false);
    CHECK(length(rotate(transform.rotation, {0, 0, -1}) - forward) < 1e-5f && std::abs(transform.position.x - place.x) < 1e-5f);

    const Character steered{.speed = 4, .turnSpeed = 600, .steer = true}; // os lados giram; para a frente é para onde ela olha
    transform.rotation = {};
    for (int i = 0; i < 9; ++i) movePlayer(physics, self, steered, transform, motion, {1, 0, 0}, false); // 90 graus para a direita
    CHECK(rotate(transform.rotation, {0, 0, -1}).x > 0.999f && std::abs(transform.position.x - place.x) < 1e-5f);
    movePlayer(physics, self, steered, transform, motion, {0, 1, 0}, false);
    CHECK(transform.position.x > place.x + 0.05f);
    CHECK(movingOf(steered, {0, -1, 0}, motion).speed == 4 && movingOf(steered, {1, 0, 0}, motion).speed > 1);
}

void singlePlayer() {
    const Game game = testGame(3);
    Host host(game, {});
    ClientSession client(game, host.connectLocal(), net::LoopbackIo::kPeer, 0);
    for (int i = 0; i < 60; ++i) {
        const double now = i / 60.0;
        host.update(now);
        client.receive(now);
        client.flush(now);
        client.present(now, 0);
    }
    CHECK(client.joined() && host.session().playerCount() == 1);
}

size_t countNamed(World& world, const char* text) {
    size_t count = 0;
    world.each<const Name>([&](Entity, const Name& name) { count += name.value == StringId(text); });
    return count;
}

// Cada pessoa recebe só o que é para ela ver. O que some para uma volta inteiro, também com perda de pacotes.
void audiences() {
    Match match(3);
    match.network.loss = 0.2;
    match.network.latency = 0.02;
    ClientSession& first = match.connect();
    ClientSession& second = match.connect();
    match.run(3);
    World& world = match.server.world();
    const auto idOf = [](const ClientSession& client) { return client.world().find<Networked>(client.player())->id; };
    const Entity ana = Match::byId(world, idOf(first)), caio = Match::byId(world, idOf(second));
    const auto make = [&](const char* name) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = {5, 1, 5}});
        world.add<Name>(entity, {StringId(name)});
        world.add<Networked>(entity);
        return entity;
    };
    const auto seen = [&](const char* name, size_t byFirst, size_t bySecond) {
        return countNamed(first.world(), name) == byFirst && countNamed(second.world(), name) == bySecond;
    };
    const Entity letter = make("carta");
    const Entity stamp = make("selo");
    setParent(world, stamp, letter); // vai junto
    world.add<Audience>(letter, {{ana}});
    match.run(1);
    CHECK(seen("carta", 1, 0) && seen("selo", 1, 0));
    world.get<Transform>(letter).position = {7, 1, 5};
    world.get<Audience>(letter).people = {caio};
    match.run(1);
    CHECK(seen("carta", 0, 1) && seen("selo", 0, 1));
    world.remove<Audience>(letter);
    match.run(1);
    CHECK(seen("carta", 1, 1) && seen("selo", 1, 1));
    for (int i = 0; i < 40; ++i) { // muda de dono antes de a rede confirmar
        world.add<Audience>(letter, {i % 2 ? std::vector{ana} : std::vector{caio}});
        match.run(0.05);
    }
    match.run(1);
    CHECK(seen("carta", 1, 0) && seen("selo", 1, 0));

    // Uma da cena, que todos já tinham no arquivo.
    const Entity wheel = Match::byId(world, 2);
    world.add<Audience>(wheel, {{ana}});
    match.run(1);
    CHECK(first.world().alive(Match::byId(first.world(), 2)) && !second.world().alive(Match::byId(second.world(), 2)));
    world.remove<Audience>(wheel);
    match.run(1);
    const Entity again = Match::byId(second.world(), 2);
    CHECK(second.world().has<Spin>(again) && second.world().has<Model>(again));
    CHECK(length(second.world().get<Transform>(again).position - world.get<Transform>(wheel).position) < 0.001f);

    // Uma pessoa some para a outra com o que leva, mas não para si mesma.
    const Entity hat = make("chapéu");
    world.add<Attachment>(hat, {StringId(), 0, caio});
    world.add<Audience>(caio, {});
    match.run(1);
    CHECK(second.joined() && !first.world().alive(Match::byId(first.world(), idOf(second))) && seen("chapéu", 0, 1));
    world.destroy(hat); // some do mundo enquanto só uma a vê
    world.destroy(letter);
    world.destroy(stamp);
    world.remove<Audience>(caio);
    ClientSession& third = match.connect();
    match.run(3);
    CHECK(third.joined() && first.world().alive(Match::byId(first.world(), idOf(second))));
    CHECK(seen("chapéu", 0, 0) && seen("carta", 0, 0) && countNamed(third.world(), "carta") == 0);
    CHECK(networkedCount(first.world()) == 6 && networkedCount(second.world()) == 6 && networkedCount(third.world()) == 6);
}

// O que uma pessoa não vê não a barra, e a previsão dela concorda com o servidor.
void unseenWalls() {
    for (const bool sees : {true, false}) {
        Match match(0);
        match.network.latency = 0.03;
        ClientSession& walker = match.connect();
        ClientSession& other = match.connect();
        match.run(1);
        World& world = match.server.world();
        const auto person = [&](const ClientSession& client) { return Match::byId(world, client.world().find<Networked>(client.player())->id); };
        const Entity wall = world.create();
        world.add<Transform>(wall, {.position = {0, 2, 15}, .rotation = {}, .scale = {400, 4, 1}});
        world.add<Body>(wall);
        world.add<Networked>(wall);
        world.add<Audience>(wall, {{person(sees ? walker : other)}});
        match.run(0.5);
        match.run(1.5, {0, -1});
        const float z = world.get<Transform>(person(walker)).position.z;
        CHECK(sees ? z > 15.9f : z < 10);
        match.run(0.5);
        CHECK(length(world.get<Transform>(person(walker)).position - walker.world().get<Transform>(walker.player()).position) < 0.001f);
        const auto hit = match.server.physics().raycast({0, 1, 20}, {0, 0, -10}, person(walker)); // nem aos raios que saem dela
        CHECK(hit.has_value() == sees);
        CHECK(match.server.physics().raycast({0, 1, 20}, {0, 0, -10}).has_value());
    }
}

// Dois jogadores atravessam o portal da demonstração, com perda de pacotes; outros entram durante e depois da troca.
void changingScenes() {
    FakeNetwork network;
    network.loss = 0.15;
    network.duplicate = 0.05;
    network.latency = 0.04;
    network.jitter = 0.03;
    const Game game = loadGame(DEMO_GAME);
    const auto serverIo = network.open(kServer);
    ServerSession server(game, {.maxPlayers = 8});
    server.listen(*serverIo);
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> ios;
    std::vector<std::unique_ptr<ClientSession>> clients;
    const auto connect = [&]() -> ClientSession& {
        ios.push_back(network.open({2, static_cast<uint16_t>(ios.size())}));
        clients.push_back(std::make_unique<ClientSession>(game, *ios.back(), kServer, network.now));
        return *clients.back();
    };
    const auto run = [&](double seconds, PlayerInput input = {}) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server.step(network.now);
            for (const auto& client : clients) {
                client->receive(network.now);
                client->step(client == clients.front() ? input : PlayerInput{});
                client->flush(network.now);
                client->present(network.now, 1);
            }
        }
    };
    // Tudo que está na rede é igual nos dois lados, inclusive quem está dentro de quem.
    const auto same = [&](ClientSession& client) {
        bool equal = networkedCount(client.world()) == networkedCount(server.world());
        server.world().each<const Networked>([&](Entity entity, const Networked& networked) {
            const Entity seen = Match::byId(client.world(), networked.id);
            if (!client.world().alive(seen)) return void(equal = false);
            const Name* name = server.world().find<Name>(entity);
            const Name* seenName = client.world().find<Name>(seen);
            equal &= (name ? name->value : StringId()) == (seenName ? seenName->value : StringId());
            equal &= server.world().has<Parent>(entity) == client.world().has<Parent>(seen);
            if (!server.world().has<Spin>(entity) && !server.world().has<Slide>(entity))
                equal &= length(worldTransform(server.world(), entity).position - worldTransform(client.world(), seen).position) < 0.6f;
        });
        return equal;
    };
    ClientSession& first = connect();
    ClientSession& second = connect();
    run(3);
    CHECK(first.joined() && second.joined() && server.sceneName() == "main.json");
    CHECK(countNamed(first.world(), "Moeda") == 6 && countNamed(first.world(), "Véu") == 4);
    const size_t before = first.world().size();

    const Entity walker = Match::byId(server.world(), first.world().get<Networked>(first.player()).id);
    const Entity elevator = *named(server.world(), "Elevador");
    server.world().get<Transform>(walker).position = worldTransform(server.world(), *named(server.world(), "Portal")).position + Vec3{0, 1.1f, 0};
    ClientSession& between = connect(); // chega no meio da troca
    run(0.12);
    run(3);
    CHECK(server.sceneName() == "cave.json" && server.playerCount() == 3);
    CHECK(server.world().alive(walker) && !server.world().alive(elevator));
    ClientSession& late = connect();
    run(3);
    for (ClientSession* client : {&first, &second, &between, &late}) {
        CHECK(!client->closed() && client->joined());
        CHECK(countNamed(client->world(), "Moeda") == 10 && countNamed(client->world(), "Elevador") == 0); // criadas pelo script
        CHECK(countNamed(client->world(), "Tocha") == 6 && client->settings().fogDistance == 0);
        CHECK(same(*client));
    }
    CHECK(first.world().size() < before);

    // O personagem continua respondendo na hora e parando nas paredes da cena nova.
    const float from = first.world().get<Transform>(first.player()).position.z;
    run(0.5 / kTickRate, {0, 1});
    CHECK(first.world().get<Transform>(first.player()).position.z > from + 0.1f);
    run(2, {0, 1});
    const float wall = server.world().get<Transform>(walker).position.z;
    CHECK(wall > 15 && wall < 16.3f);
    CHECK(std::abs(first.world().get<Transform>(first.player()).position.z - wall) < 0.05f);

    // De volta, e de novo a mesma cena: recomeça do zero.
    server.changeScene("main.json");
    run(3);
    CHECK(countNamed(second.world(), "Elevador") == 1 && countNamed(second.world(), "Tocha") == 0 && same(second) && same(late));
    server.world().destroy(*named(server.world(), "Cubo giratório"));
    server.changeScene("main.json");
    server.changeScene("main.json"); // duas seguidas: quem ainda carregava a primeira
    run(3);
    CHECK(countNamed(second.world(), "Cubo giratório") == 1 && same(first) && same(between));
    // Slide parte do começo da cena.
    const float height = server.world().get<Transform>(*named(server.world(), "Elevador")).position.y;
    CHECK(height > 0.55f && height < 11.4f);
    run(6);
    CHECK(server.world().get<Transform>(*named(server.world(), "Elevador")).position.y > 0.55f);

    // Na fase 2D, cada pessoa vira uma imagem presa ao plano; na volta, é um modelo de novo.
    server.changeScene("platformer.json");
    run(3);
    for (ClientSession* client : {&first, &second, &late}) CHECK(countNamed(client->world(), "Gosma") == 5 && client->joined());
    const auto self = [&] { return first.player(); };
    CHECK(first.world().has<Sprite>(self()) && !first.world().has<Model>(self()) && first.world().get<Character>(self()).flat);
    CHECK(first.world().get<CameraRig>(self()).mode == StringId("flat"));
    const float start = first.world().get<Transform>(self()).position.x;
    run(1, {1, 1});
    const Vec3 walked = first.world().get<Transform>(self()).position;
    CHECK(walked.x > start + 7 && std::abs(walked.z) < 0.01f && std::abs(walked.y - 5) < 0.1f);
    CHECK(length(server.world().get<Transform>(walker).position - walked) < 1.5f);
    run(0.5);
    CHECK(length(server.world().get<Transform>(walker).position - first.world().get<Transform>(self()).position) < 0.05f);
    server.changeScene("main.json");
    run(3);
    CHECK(!first.world().has<Sprite>(self()) && first.world().has<Model>(self()) && !first.world().get<Character>(self()).flat);
    CHECK(first.world().get<CameraRig>(self()).mode != StringId("flat") && same(first));

    server.changeScene("nada.json"); // só uma mensagem
    run(1);
    CHECK(server.sceneName() == "main.json" && first.joined());

    // Outro objeto reutilizável já é outro jogo.
    Game other = game;
    other.objects.set("torch.json", R"({"version": 1, "entities": [{}]})");
    CHECK(contentHash(other) != contentHash(game));
}

// Um passageiro em um elevador e outro em um carrossel que também anda: na tela, os pés não saem do lugar.
void riding() {
    FakeNetwork network;
    network.loss = 0.05;
    network.latency = 0.05;
    network.jitter = 0.01;
    Game game = testGame(0);
    game.scenes["main.json"] = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [400, 1, 400]}, "Body": {}}},
        {"networked": true, "components": {"Name": {"value": "elevador"}, "Transform": {"position": [0, 0.5, 0], "scale": [4, 1, 4]},
            "Body": {"motion": "kinematic"}, "Slide": {"path": [0, 10, 0], "seconds": 6}}},
        {"networked": true, "components": {"Name": {"value": "carrossel"}, "Transform": {"position": [30, 0.5, 0], "scale": [8, 1, 8]},
            "Body": {"motion": "kinematic"}, "Slide": {"path": [6, 0, 0], "seconds": 6}, "Spin": {"degreesPerSecond": [0, 60, 0]}}},
        {"components": {"Transform": {"position": [0, 2.02, 0]}, "Spawn": {}}},
        {"components": {"Transform": {"position": [30, 2.02, 2]}, "Spawn": {}}}]})";
    const auto serverIo = network.open(kServer);
    ServerSession server(game, {.maxPlayers = 2});
    server.listen(*serverIo);
    const std::array ios{network.open({2, 1}), network.open({2, 2})};
    std::vector<std::unique_ptr<ClientSession>> clients;
    PlayerInput input;
    float farthest[2]{}, sway[2]{}, apart = 0;
    int flying = 0;
    const auto feet = [](World& world, Entity person, const char* platform) { // no espaço da plataforma, sem a escala
        const Transform& place = world.get<Transform>(*named(world, platform));
        return rotate(inverse(place.rotation), world.get<Transform>(person).position - place.position);
    };
    Vec3 usual[2];
    const auto run = [&](double seconds, bool measure) {
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 1.0 / kTickRate;
            server.step(network.now);
            for (const auto& client : clients) {
                client->receive(network.now);
                client->step(client == clients.front() ? input : PlayerInput{});
                client->flush(network.now);
            }
            for (const float alpha : {0.0f, 0.5f, 0.99f}) // três quadros por passo
                for (size_t i = 0; i < clients.size(); ++i) {
                    ClientSession& client = *clients[i];
                    client.present(network.now + alpha / kTickRate, alpha);
                    if (!measure) continue;
                    World& world = client.world();
                    const Entity mine = client.player();
                    const Vec3 place = feet(world, mine, i == 0 ? "elevador" : "carrossel");
                    if (length(usual[i]) == 0) usual[i] = place;
                    farthest[i] = std::max(farthest[i], std::abs(place.y - 1.5f));
                    sway[i] = std::max(sway[i], length(place - usual[i]));
                    world.each<const Player, const Moving>([&](Entity person, const Player&, const Moving& moving) {
                        flying += !moving.grounded;
                        if (person == mine) return;
                        apart = std::max(apart, std::abs(feet(world, person, i == 0 ? "carrossel" : "elevador").y - 1.5f));
                    });
                }
        }
    };
    for (const auto& io : ios) {
        clients.push_back(std::make_unique<ClientSession>(game, *io, kServer, network.now));
        run(0.5, false);
    }
    run(1, false);
    run(12, true);
    CHECK(farthest[0] < 0.01f && farthest[1] < 0.01f && apart < 0.01f);
    CHECK(sway[0] < 0.01f && sway[1] < 0.01f);
    CHECK(flying == 0);

    // Pula com a plataforma em movimento, e volta a ficar firme nela.
    input = {0, 0, 1};
    run(0.1, false);
    CHECK(!clients[0]->world().get<Moving>(clients[0]->player()).grounded);
    input = {};
    run(1.9, false);
    run(3, true);
    CHECK(farthest[0] < 0.01f && apart < 0.01f && flying == 0);
}

// Criado durante a partida com partes dentro, visto por quem estava e por quem chega.
// Um personagem que anda sozinho: os jogadores o veem andar, sem atravessar a parede, e esbarram nele.
// Entrar em um carro, dirigir com a rede ruim, levar um passageiro e sair.
void driving() {
    Match match(0);
    match.game.actions = {"jump", "use", "handbrake"};
    match.game.scenes["main.json"] = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [900, 1, 900]}, "Body": {}}},
        {"networked": true, "components": {"Name": {"value": "carro"}, "Transform": {"position": [0, 0.9, 0]},
            "Body": {"motion": "dynamic", "mass": 1200, "size": [1.8, 0.8, 4]}, "Vehicle": {}, "Script": {"asset": "car.luau"}}, "children": [
            {"components": {"Transform": {"position": [-0.8, -0.35, -1.3]}, "Wheel": {"steer": 32}}},
            {"components": {"Transform": {"position": [0.8, -0.35, -1.3]}, "Wheel": {"steer": 32}}},
            {"components": {"Transform": {"position": [-0.8, -0.35, 1.3]}, "Wheel": {"drive": true}}},
            {"components": {"Transform": {"position": [0.8, -0.35, 1.3]}, "Wheel": {"drive": true}}},
            {"components": {"Transform": {"position": [-0.4, 0.6, 0]}, "Seat": {"driver": true}}},
            {"components": {"Transform": {"position": [0.4, 0.6, 0]}, "Seat": {"exit": [2, 0, 0]}}}]},
        {"components": {"Transform": {"position": [-2.4, 1.02, 0]}, "Spawn": {}}},
        {"components": {"Transform": {"position": [2.4, 1.02, 0]}, "Spawn": {}}}]})";
    const std::filesystem::path root = "session_driving_test";
    std::filesystem::create_directories(root / "scripts");
    writeTextFile(root / "scripts/car.luau", R"(
        local people = 0
        function onSit(person, seat)
            people += 1
            assert(person.vehicle == entity and seat.parent == entity)
            entity.name = `carro {people}`
        end
        function onStandUp(person)
            people -= 1
            assert(person.vehicle == nil)
            entity.name = `carro {people}`
        end
    )");
    match.game.root = root;
    match.network.loss = 0.05;
    match.network.latency = 0.05;
    match.network.jitter = 0.02;
    ServerSession server(match.game, {});
    server.listen(*match.serverIo);
    const auto io = match.network.open({2, 9}), otherIo = match.network.open({2, 10});
    ClientSession driver(match.game, *io, kServer, 0), other(match.game, *otherIo, kServer, 0);
    PlayerInput input, otherInput;
    float worstJump = 0, worstSeat = 0; // salto na imagem por quadro, fora do que a velocidade explica
    const auto carOf = [](World& world) {
        Entity car;
        world.each<const Vehicle>([&](Entity entity, const Vehicle&) { car = entity; });
        return car;
    };
    std::optional<Vec3> last;
    const auto run = [&](double seconds) {
        for (const double end = match.network.now + seconds; match.network.now < end;) {
            match.network.now += 1.0 / kTickRate;
            server.step(match.network.now);
            for (ClientSession* client : {&driver, &other}) {
                client->receive(match.network.now);
                client->step(client == &driver ? input : otherInput);
                client->flush(match.network.now);
                client->present(match.network.now, 1);
            }
            if (driver.vehicle() == Entity{}) {
                last.reset();
                continue;
            }
            const Transform car = driver.world().get<Transform>(driver.vehicle());
            const float speed = length(server.physics().vehicleState(carOf(server.world()))->velocity);
            if (last) worstJump = std::max(worstJump, length(car.position - *last) - speed / kTickRate);
            last = car.position;
            const Transform me = driver.world().get<Transform>(driver.player());
            worstSeat = std::max(worstSeat, length(me.position - (car.position + rotate(car.rotation, {-0.4f, 0.6f, 0}))));
        }
    };
    const auto press = [&](PlayerInput& who, uint32_t action) {
        who.actions = action;
        run(0.2);
        who.actions = 0;
        run(0.5);
    };
    run(2);
    CHECK(driver.joined() && other.joined() && driver.vehicle() == Entity{});
    CHECK(driver.world().has<Vehicle>(carOf(driver.world())));

    press(input, 2);
    CHECK(driver.seated() && driver.vehicle() == carOf(driver.world()) && named(server.world(), "carro 1"));
    CHECK(driver.world().get<Moving>(driver.player()).seated);
    press(otherInput, 2);
    CHECK(other.seated() && other.vehicle() == Entity{} && named(server.world(), "carro 2"));

    input = {.x = 0, .z = 1};
    run(3);
    const Entity car = carOf(server.world());
    const float speed = -server.physics().vehicleState(car)->velocity.z;
    CHECK(speed > 15);
    input.x = 1; // para a direita, sem parar de acelerar
    run(2);
    CHECK(server.world().get<Transform>(car).position.x > 3);
    CHECK(driver.world().get<Driving>(driver.vehicle()).steer > 0.05f);
    // Quem vai junto fica no seu lugar, onde o carro aparece para ele.
    const Transform seen = other.world().get<Transform>(carOf(other.world()));
    const Transform passenger = other.world().get<Transform>(other.player());
    CHECK(length(passenger.position - (seen.position + rotate(seen.rotation, {0.4f, 0.6f, 0}))) < 0.01f);
    // Uma roda gira.
    float spun = 0;
    driver.world().each<const WheelPose>([&](Entity, const WheelPose& pose) { spun = std::max(spun, std::abs(pose.angle)); });
    CHECK(spun > 0);

    input = {.x = 0, .z = 0, .actions = 4}; // freio de mão
    run(5);
    CHECK(length(server.physics().vehicleState(car)->velocity) < 0.2f);
    const Vec3 official = server.world().get<Transform>(car).position;
    CHECK(length(driver.world().get<Transform>(driver.vehicle()).position - official) < 0.05f);
    CHECK(worstJump < 0.15f && worstSeat < 0.01f);

    input = {};
    run(0.3);
    press(input, 2);
    CHECK(!driver.seated() && driver.vehicle() == Entity{} && named(server.world(), "carro 1"));
    const uint32_t driverId = driver.world().get<Networked>(driver.player()).id;
    const Vec3 out = server.world().get<Transform>(Match::byId(server.world(), driverId)).position;
    CHECK(length(out - official) > 1.2f && length(out - official) < 3.5f && std::abs(out.y - 1) < 0.2f);
    input.z = -1; // anda de novo
    run(1);
    CHECK(length(driver.world().get<Transform>(driver.player()).position - out) > 2);
    // Descer com ele andando não dá um salto na imagem.
    input = {};
    run(1);
    const Vec3 carAt = server.world().get<Transform>(car).position;
    server.world().get<Transform>(Match::byId(server.world(), driverId)).position = carAt + rotate(server.world().get<Transform>(car).rotation, {-2.4f, 0.4f, 0});
    run(1);
    press(input, 2);
    CHECK(driver.vehicle() != Entity{});
    input = {.x = 0, .z = 1};
    run(2);
    const Entity seenCar = driver.vehicle();
    Vec3 before = driver.world().get<Transform>(seenCar).position;
    float fastest = 0, backwards = 0;
    input = {.x = 0, .z = 0, .actions = 2};
    for (int i = 0; i < 40; ++i) {
        run(1.0 / kTickRate - 1e-6);
        const Vec3 now = driver.world().get<Transform>(seenCar).position;
        fastest = std::max(fastest, length(now - before));
        const Vec3 front = rotate(driver.world().get<Transform>(seenCar).rotation, {0, 0, -1});
        backwards = std::max(backwards, -dot(now - before, front));
        before = now;
    }
    CHECK(!driver.seated() && fastest < 0.45f && backwards < 0.1f);
    input = {};
    // O carro some: quem estava nele fica em pé.
    destroyTree(server.world(), car);
    run(0.5);
    CHECK(!other.seated() && other.world().get<Moving>(other.player()).grounded);
    std::filesystem::remove_all(root);
}

void walkers() {
    Match match(0);
    match.game.scenes["main.json"] = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [400, 1, 400]}, "Body": {}}},
        {"components": {"Transform": {"position": [0, 1.5, 0], "scale": [1, 3, 12]}, "Body": {}}},
        {"networked": true, "components": {"Name": {"value": "guarda"}, "Transform": {"position": [-6, 1.02, 0]},
            "Character": {"speed": 4}, "Script": {"asset": "guard.luau"}}},
        {"components": {"Transform": {"position": [6, 1.02, 9]}, "Spawn": {}}}]})";
    const std::filesystem::path root = "session_walkers_test";
    std::filesystem::create_directories(root / "scripts");
    writeTextFile(root / "scripts/guard.luau", R"(
        function onArrive(reached) entity.name = if reached then "chegou" else "desistiu" end
        entity:walkTo(vector.create(6, 0, 0))
    )");
    match.game.root = root;
    ServerSession server(match.game, {});
    server.listen(*match.serverIo);
    const auto io = match.network.open({2, 9});
    ClientSession client(match.game, *io, kServer, 0);
    bool grounded = true;
    float inside = 10, fastest = 0;
    const auto run = [&](double seconds) {
        for (const double end = match.network.now + seconds; match.network.now < end;) {
            match.network.now += 1.0 / kTickRate;
            server.step(match.network.now);
            client.receive(match.network.now);
            client.step({});
            client.flush(match.network.now);
            client.present(match.network.now, 1);
            client.world().each<const Character, const Moving, const Transform>(
                [&](Entity entity, const Character&, const Moving& moving, const Transform& transform) {
                    if (entity == client.player()) return;
                    grounded &= moving.grounded;
                    fastest = std::max(fastest, moving.speed);
                    const Vec3 at = transform.position;
                    inside = std::min(inside, std::max(std::abs(at.x) - 0.5f, std::abs(at.z) - 6));
                });
        }
    };
    run(10);
    const auto guard = named(client.world(), "chegou");
    CHECK(guard && length(client.world().get<Transform>(*guard).position - Vec3{6, 1.02f, 0}) < 0.2f);
    CHECK(grounded && inside > 0.4f && fastest == 4);
    CHECK(client.world().has<Body>(*guard) && client.world().get<Moving>(*guard).speed == 0);
    // Parado, não gasta a rede.
    const Transform before = server.world().get<Transform>(*named(server.world(), "chegou"));
    run(1);
    CHECK(server.world().get<Transform>(*named(server.world(), "chegou")) == before);
    std::filesystem::remove_all(root);
}

void nestedObjects() {
    Match match(1);
    match.network.loss = 0.3;
    ObjectLibrary objects;
    objects.set("post.json", R"({"version": 1, "entities": [{"components": {"Name": {"value": "poste"}, "Transform": {}},
        "children": [{"components": {"Name": {"value": "luz"}, "Transform": {"position": [0, 3, 0]}}}]}]})");
    ClientSession& client = match.connect();
    match.run(1);
    World& world = match.server.world();
    const Entity post = loadTree(createGameRegistry(), objects.original("post.json"), world);
    for (const Entity entity : treeOf(world, post)) world.add<Networked>(entity);
    world.get<Transform>(post).position = {10, 0, 0};
    match.run(2);
    ClientSession& late = match.connect();
    match.run(2);
    for (ClientSession* each : {&client, &late}) {
        const auto light = named(each->world(), "luz");
        CHECK(light && length(worldTransform(each->world(), *light).position - Vec3{10, 3, 0}) < 0.001f);
    }
    destroyTree(world, post);
    match.run(2);
    CHECK(!named(client.world(), "poste") && !named(client.world(), "luz"));
}

// Uma bola quebra o vidro, mas não a parede; o que se parte some, com o que está nele, e os clientes ficam sabendo.
void breaking() {
    Match match(0);
    match.game.scenes["main.json"] = R"({"version": 1, "entities": [
        {"components": {"Transform": {"position": [0, -0.5, 0], "scale": [400, 1, 400]}, "Body": {}}},
        {"networked": true, "components": {"Name": {"value": "vidro"}, "Transform": {"position": [0, 1.5, 0], "scale": [3, 3, 0.2]},
            "Model": {}, "Body": {}, "Breakable": {"speed": 5, "pieces": 7}},
            "children": [{"components": {"Name": {"value": "adesivo"}, "Transform": {}}}]},
        {"networked": true, "components": {"Name": {"value": "parede"}, "Transform": {"position": [10, 1.5, 0], "scale": [3, 3, 1]},
            "Model": {}, "Body": {}, "Breakable": {"speed": 30}}},
        {"networked": true, "components": {"Name": {"value": "bola"}, "Transform": {"position": [0, 1.5, 5]}, "Body": {"motion": "dynamic", "shape": "sphere"}}},
        {"networked": true, "components": {"Name": {"value": "outra"}, "Transform": {"position": [10, 1.5, 5]}, "Body": {"motion": "dynamic", "shape": "sphere"}}},
        {"components": {"Transform": {"position": [30, 1.02, 30]}, "Spawn": {}}}]})";
    ServerSession server(match.game, {});
    server.listen(*match.serverIo);
    const auto io = match.network.open({2, 9});
    ClientSession client(match.game, *io, kServer, 0);
    std::optional<Broken> seen;
    uint32_t pieces = 0;
    const auto run = [&](double seconds) {
        for (const double end = match.network.now + seconds; match.network.now < end;) {
            match.network.now += 1.0 / kTickRate;
            server.step(match.network.now);
            client.receive(match.network.now);
            client.step({});
            client.flush(match.network.now);
            client.present(match.network.now, 1);
            client.world().each<const Broken, const Breakable, const Model>([&](Entity, const Broken& broken, const Breakable& breakable, const Model&) {
                seen = broken;
                pieces = breakable.pieces;
            });
        }
    };
    run(1);
    const size_t before = networkedCount(server.world());
    CHECK(named(client.world(), "vidro") && named(client.world(), "adesivo") && !seen);
    server.world().get<Transform>(*named(server.world(), "bola")).position = {0, 1.5f, 5};
    server.world().get<Transform>(*named(server.world(), "outra")).position = {10, 1.5f, 5};
    run(0.1);
    server.physics().setVelocity(*named(server.world(), "bola"), {0, 3, -14});
    server.physics().setVelocity(*named(server.world(), "outra"), {0, 3, -14});
    run(0.8);
    CHECK(!named(server.world(), "vidro") && !named(client.world(), "vidro") && !named(client.world(), "adesivo"));
    CHECK(seen && pieces == 7 && std::abs(seen->point.z) < 0.6f && seen->force > 3);
    CHECK(named(client.world(), "parede"));
    run(2);
    CHECK(networkedCount(server.world()) == before - 1); // o aviso também some; o adesivo não era de rede
    bool left = false;
    client.world().each<const Broken>([&](Entity, const Broken&) { left = true; });
    CHECK(!left);
}

} // namespace

int main() {
    breaking();
    audiences();
    unseenWalls();
    changingScenes();
    driving();
    walkers();
    nestedObjects();
    riding();
    replication();
    prediction();
    smoothness();
    posing();
    shaping();
    teleporting();
    speedLimit();
    jumping();
    looseBodies();
    silentClient();
    slowComputer();
    differentScene();
    singlePlayer();
    demoScripts();
    demoScreens();
    characters();
    turning();
    progress();
    banning();
    knownServers();
    hostileClient();
    return testResult();
}
