#include "check.h"

#include <engine/animation/pose_data.h>
#include <engine/core/file.h>
#include <engine/physics/character.h>
#include <engine/scene/audience.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>
#include <engine/script/scripts.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace eng;

namespace {

// Pasta de scripts, dentro da de compilação, e um mundo pequeno. Os scripts informam o que
// aconteceu mudando nomes e posições.
struct Stage {
    std::filesystem::path folder = "script_tests_files";
    Registry registry;
    World world;
    std::optional<PhysicsWorld> physics;
    std::optional<Scripts> scripts;

    Stage() {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        registerSceneComponents(registry);
        registerPhysicsComponents(registry);
        registerScriptComponents(registry);
        physics.emplace(world, PhysicsWorld::Mode::Simulate);
    }
    ~Stage() {
        scripts.reset();
        std::filesystem::remove_all(folder);
    }
    void file(const std::string& name, std::string_view text) { writeTextFile(folder / name, text); }
    Entity add(Vec3 position = {}) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = position});
        world.add<Name>(entity);
        world.add<Networked>(entity);
        return entity;
    }
    Entity scripted(std::string_view text, const Json& values = {}) {
        const std::string name = "test" + std::to_string(count_++) + ".luau";
        file(name, text);
        const Entity entity = add();
        world.add<Script>(entity, {StringId(name), values});
        return entity;
    }
    void start(const std::string& game = "") {
        scripts.emplace(world, registry, *physics, ScriptConfig{folder, game, {"jump", "fire"}});
    }
    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            scripts->step(1.0f / 60);
            physics->step(1.0f / 60);
            for (const Contact& contact : physics->takeContacts()) scripts->touched(contact);
        }
    }
    const std::string& name(Entity entity) { return world.get<Name>(entity).value.text(); }

private:
    int count_ = 0;
};

void values() {
    Stage stage;
    const Entity entity = stage.scripted(R"(
        assert(values.path == vector.create(1, 2, 3) and values.list[2] == "b" and values.on)
        assert(not pcall(function() values.on = false end))
        entity:teleport(vector.create(7, 8, 9), vector.create(0, 90, 0))
        assert(entity.position == vector.create(7, 8, 9) and entity.Leap.count == 1)
        entity:teleport(vector.zero)
        assert(entity.position == vector.zero and entity.Leap.count == 2 and math.abs(entity.rotation.y - 90) < 0.01)
        entity.position += values.path
        entity.rotation = vector.create(10, 200, -30)
        assert(vector.magnitude(entity.rotation - vector.create(10, -160, -30)) < 0.01)
        entity.Model = {color = "#FF0000"}
        entity.Model.texture = "a.png"
        entity.Sound = {asset = "x.wav", volume = 0.5}
        entity.Sound = nil
        assert(entity.Sound == nil and entity.Body == nil and entity.Model.color == "#FF0000")
        local t = {[entity] = 7}
        assert(t[world.find("alvo")] == nil and typeof(entity) == "Entity")
        entity.name = "alvo"
        assert(t[world.find("alvo")] == 7 and #world.findAll("alvo") == 1 and #world.with("Model") == 1)
        entity.name = "ok"
    )", Json::parse(R"({"path": [1, 2, 3], "list": ["a", "b"], "on": true})"));
    stage.start();
    stage.run(1);
    CHECK(stage.name(entity) == "ok");
    CHECK((stage.world.get<Transform>(entity).position == Vec3{1, 2, 3}));
    CHECK((stage.world.get<Model>(entity).color == Color8{255, 0, 0}));
    CHECK(stage.world.get<Model>(entity).texture == StringId("a.png"));
}

// Cada linha deve falhar com um erro comum, sem afetar a engine.
void mistakes() {
    Stage stage;
    const Entity entity = stage.scripted(R"(
        local fixed = world.find("fixo")
        local bad = {
            function() entity.posicao = 1 end,
            function() entity.Model = {cor = "#FFFFFF"} end,
            function() entity.Model = {color = "vermelho"} end,
            function() entity.Transform.position = 3 end,
            function() entity.position = vector.create(0 / 0, 0, 0) end,
            function() entity:teleport(vector.create(0 / 0, 0, 0)) end,
            function() fixed:teleport(vector.zero) end,
            function() entity.position = vector.create(math.huge, 0, 0) end,
            function() entity.name = string.rep("x", 101) end,
            function() entity.alive = false end,
            function() entity.destroy = nil end,
            function() entity:explode() end,
            function() entity:down("fire") end,
            function() fixed.position = vector.zero end,
            function() fixed:destroy() end,
            function() world.create({Nada = {}}) end,
            function() world.create({Body = {mass = "leve"}}) end,
            function() world.create(3) end,
            function() world.novo = 1 end,
            function() require("nada") end,
            function() require("../fora") end,
            function() require("loop") end,
            function() local t = {}; t.t = t; entity.Script = {values = t} end,
            function() getmetatable(entity).__index = nil end,
            function() entity.position.x = 1 end,
        }
        for i, f in bad do
            local ok, message = pcall(f)
            if ok or not string.find(message, ":") then entity.name = "falhou " .. i; return end
        end
        entity.name = #world.with("Transform") == 2 and "ok" or "sobrou entidade"
    )");
    stage.file("loop.luau", "return require('loop')");
    const Entity fixed = stage.add();
    stage.world.get<Name>(fixed).value = StringId("fixo");
    stage.world.remove<Networked>(fixed);
    stage.start();
    stage.run(1);
    CHECK(stage.name(entity) == "ok");
    if (stage.name(entity) != "ok") std::printf("%s\n", stage.name(entity).c_str());
}

void timing() {
    Stage stage;
    const Entity entity = stage.scripted(R"(
        local steps = 0
        function onStep(seconds) steps += 1; entity.position = vector.create(steps, seconds * 60, 0) end
        spawn(function(text) wait(0.5); entity.name = text .. steps end, "passos ")
        wait(0.25)
        entity.name = "meio"
    )");
    const Entity broken = stage.scripted(R"(
        local calls = 0
        function onStep() calls += 1; entity.name = tostring(calls); error("de propósito") end
    )");
    const Entity waits = stage.scripted("function onStep() entity.name = tostring(pcall(wait, 1)) end");
    stage.start();
    stage.run(14);
    CHECK(stage.name(entity).empty());
    stage.run(4);
    CHECK(stage.name(entity) == "meio");
    stage.run(20);
    CHECK(stage.name(entity) == "passos 29" || stage.name(entity) == "passos 30");
    CHECK(stage.world.get<Transform>(entity).position.x == 38);
    CHECK(stage.name(broken) == "1"); // parou no primeiro erro
    CHECK(stage.name(waits).starts_with("false"));
}

// Laço sem fim e memória sem limite param só o script culpado.
void limits() {
    Stage stage;
    const Entity loop = stage.scripted("entity.name = 'a'; while true do pcall(function() while true do end end) end");
    const Entity memory = stage.scripted(R"(
        local ok = pcall(function() local t = {} for i = 1, 1e9 do t[i] = string.rep("x", 1e6) .. i end end)
        entity.name = tostring(ok)
    )");
    const Entity after = stage.scripted("local t = {} for i = 1, 100 do t[i] = string.rep('x', 1e6) .. i end entity.name = 'ok'");
    const Entity recursion = stage.scripted(R"(
        local deepest = 0
        function again(depth) deepest = depth; entity:send("again", depth + 1) end
        again(1)
        local function nested() spawn(nested) end
        entity.name = tostring(pcall(nested)) .. deepest
    )");
    const Entity fine = stage.scripted("entity.name = 'ok'");
    stage.start();
    const auto start = std::chrono::steady_clock::now();
    stage.run(2);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(6));
    CHECK(stage.name(loop) == "a" && stage.name(fine) == "ok");
    CHECK(stage.name(memory) == "false");
    CHECK(stage.name(after) == "ok"); // a memória voltou para os outros
    CHECK(stage.name(recursion).starts_with("true") && stage.name(recursion).size() == 6); // parou perto de 30
}

void worldAccess() {
    Stage stage;
    const Entity floor = stage.add({0, -0.5f, 0});
    stage.world.get<Transform>(floor).scale = {50, 1, 50};
    stage.world.add<Body>(floor);
    stage.file("ball.luau", R"(
        function setup(text) entity.name = text end
        function onTouch(other, position, speed)
            if speed > 1 then entity.name = "bateu em " .. other.name; wait(0.1); entity:destroy() end
        end
    )");
    const Entity maker = stage.scripted(R"(
        local ball = world.create({Transform = {position = vector.create(0, 3, 0)},
                                   Body = {motion = "dynamic", shape = "sphere"}, Script = {asset = "ball.luau"}})
        ball:send("setup", "bola")
        ball:send("naoExiste")
        assert(ball.name == "bola")
        ball.velocity = vector.create(2, 0, 0)
        assert(ball.velocity.x == 2)
        wait(0.1)
        assert(ball.position.x > 0.1)
        local hit = world.raycast(vector.create(9, 5, 9), vector.create(0, -10, 0))
        assert(hit.entity.name == "chao" and math.abs(hit.distance - 5) < 0.01 and hit.normal.y > 0.99)
        assert(world.raycast(vector.create(9, 5, 9), vector.create(0, 10, 0)) == nil)
        world.playSound("a.wav", ball.position, 0.5)
        while ball.alive do wait() end
        entity.name = "fim"
        entity:destroy()
        assert(not entity.alive and not pcall(function() return entity.name end))
        wait(0.1)
        error("não deveria continuar depois de destruída")
    )");
    stage.world.get<Name>(floor).value = StringId("chao");
    stage.start();
    stage.run(10);
    CHECK(stage.scripts->takeSounds().size() == 1);
    stage.run(90);
    CHECK(!stage.world.alive(maker));
    CHECK(stage.world.size() == 1); // só o chão
}

void players() {
    Stage stage;
    stage.file("game.luau", R"(
        local score = require("score")
        function onPlayerJoin(player) player.name = "oi"; score.total += 1 end
        function onPlayerLeave(player) score.total -= 1 end
        function onStep()
            for _, player in world.players() do
                if player:pressed("fire") then player.velocity = vector.create(0, 9, 0); player.Character.speed = 20 end
                assert(not pcall(function() player:destroy() end))
                assert(not pcall(function() player.Character = nil end))
                assert(not pcall(function() player:down("voar") end))
                score.checked = "ok"
            end
        end
    )");
    stage.file("score.luau", "return {total = 0, checked = ''}");
    const Entity board = stage.scripted("local score = require('score') function onStep() entity.name = `{score.total}{score.checked}` end");
    stage.start("game.luau");
    stage.run(1);
    const Entity player = stage.add();
    stage.world.add<Character>(player);
    stage.world.add<Motion>(player, {{}, true});
    stage.world.add<Controls>(player).pressed = 2;
    stage.scripts->playerJoined(player);
    stage.run(1);
    CHECK(stage.name(player) == "oi" && stage.name(board) == "1ok");
    CHECK(stage.world.get<Motion>(player).velocity.y == 9 && !stage.world.get<Motion>(player).grounded);
    CHECK(stage.world.get<Character>(player).speed == 20);
    stage.scripts->playerLeft(player);
    destroyTree(stage.world, player);
    stage.run(1);
    CHECK(stage.name(board) == "0ok");
}

// Quem vê o quê: a partida é que o cumpre.
void showing() {
    Stage stage;
    stage.file("game.luau", R"(
        function onPlayerJoin(player)
            world.create({Name = {value = "bilhete"}}):showTo(player)
            world.create({Name = {value = "cartaz"}}):showTo(world.players())
            world.create({Name = {value = "segredo"}}):showTo({})
            local free = world.create({Name = {value = "livre"}})
            free:showTo(player)
            free:showTo()
            assert(not pcall(function() free:showTo(free) end))
            assert(not pcall(function() free:showTo({player, 3}) end))
            player.name = if world.online() then "aberta" else "sozinho"
        end
    )");
    stage.start("game.luau");
    stage.run(1);
    const auto join = [&] {
        const Entity player = stage.add();
        stage.world.add<Character>(player);
        stage.world.add<Controls>(player);
        return player;
    };
    const Entity ana = join(), caio = join();
    stage.scripts->playerJoined(ana);
    stage.run(1);
    const auto audience = [&](const char* name) -> std::optional<std::vector<Entity>> {
        std::optional<std::vector<Entity>> people;
        stage.world.each<const Name>([&](Entity entity, const Name& own) {
            if (const Audience* found = own.value == StringId(name) ? stage.world.find<Audience>(entity) : nullptr) people = found->people;
        });
        return people;
    };
    CHECK(stage.name(ana) == "sozinho" && audience("bilhete") == std::vector{ana} && audience("cartaz") == (std::vector{ana, caio}));
    CHECK(audience("segredo") && audience("segredo")->empty() && !audience("livre"));
}

// Quem move é a partida; aqui basta o que chega a ela.
void walking() {
    Stage stage;
    Walkers walkers(stage.world, *stage.physics);
    const Entity floor = stage.add({0, -0.5f, 0});
    stage.world.get<Transform>(floor).scale = {50, 1, 50};
    stage.world.add<Body>(floor);
    const Entity wall = stage.add({0, 1, 0});
    stage.world.get<Transform>(wall).scale = {1, 2, 10};
    stage.world.add<Body>(wall);
    const Entity target = stage.add({3, 0, 8});
    stage.world.get<Name>(target).value = StringId("alvo");
    const Entity walker = stage.scripted(R"(
        entity.position = vector.create(-5, 1, 0)
        assert(not pcall(function() entity:walkTo(vector.zero) end)) -- sem Character
        entity.Character = {speed = 5}
        assert(not pcall(function() entity:walkTo(entity) end))
        assert(not pcall(function() entity:walkTo(vector.zero, 3) end))
        local path = world.findPath(entity.position, vector.create(5, 0, 0))
        assert(#path >= 2 and path[#path] == vector.create(5, 0, 0))
        assert(world.findPath(entity.position, vector.create(90, 0, 0)) == nil)
        assert(world.findPath(entity.position, vector.create(5, 0, 0), {radius = 3, height = 7}))
        local last
        function onArrive(reached) last = reached end
        entity:walkTo(vector.create(-5, 0, 6), {speed = 3})
        assert(entity.walking)
        wait(1)
        assert(entity.walking and entity.velocity == vector.zero)
        entity:stop()
        assert(not entity.walking)
        entity.position = vector.create(3, 1, 0)
        entity:walkTo(world.find("alvo"), {distance = 9})
        wait(0.1)
        assert(last == true and not entity.walking)
        entity:walkTo(world.find("alvo"))
        world.find("alvo"):destroy()
        wait(0.1)
        assert(last == false)
        entity.name = "ok"
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics, ScriptConfig{.folder = stage.folder, .walkers = &walkers});
    stage.physics->refresh();
    float fastest = 0;
    for (int i = 0; i < 90; ++i) {
        stage.scripts->step(1.0f / 60);
        for (const Walkers::Step& step : walkers.step(1.0f / 60)) fastest = std::max(fastest, length(step.velocity));
        stage.physics->step(1.0f / 60);
    }
    CHECK(stage.name(walker) == "ok" && std::abs(fastest - 3) < 0.01f);
    stage.scripts.reset();
}

// Assentos, veículos e juntas.
void seatsAndJoints() {
    Stage stage;
    Seats seats(stage.world, *stage.physics);
    const auto part = [&](const char* name, Vec3 position, Vec3 size, const char* motion) {
        const Entity entity = stage.add(position);
        stage.world.get<Name>(entity).value = StringId(name);
        stage.world.add<Body>(entity, {.motion = StringId(motion), .size = size});
        return entity;
    };
    part("chão", {0, -0.5f, 0}, {80, 1, 80}, "static");
    const Entity car = part("carro", {0, 0.9f, 0}, {1.8f, 0.8f, 4}, "dynamic");
    stage.world.get<Body>(car).mass = 1200;
    stage.world.add<Vehicle>(car);
    const auto child = [&](Vec3 position) {
        const Entity entity = stage.world.create();
        stage.world.add<Transform>(entity, {.position = position});
        stage.world.add<Parent>(entity, {car});
        return entity;
    };
    for (const float x : {-0.8f, 0.8f})
        for (const float z : {-1.3f, 1.3f}) stage.world.add<Wheel>(child({x, -0.35f, z}), {.steer = z < 0 ? 30.0f : 0.0f, .drive = z > 0});
    stage.world.add<Seat>(child({-0.4f, 0.6f, 0}), {.driver = true});
    part("parede", {-2, 1.5f, 0}, {0.4f, 3, 78}, "static"); // do lado de quem dirige
    const Entity person = stage.add({3, 1, 0});
    stage.world.get<Name>(person).value = StringId("pessoa");
    stage.world.add<Character>(person);
    stage.world.add<Motion>(person);
    part("peso", {20, 6, 0}, {0.5f, 0.5f, 0.5f}, "dynamic");
    part("bloco", {24, 6, 0}, {0.5f, 0.5f, 0.5f}, "dynamic");
    const Entity script = stage.scripted(R"(
        local car, person, weight = world.find("carro"), world.find("pessoa"), world.find("peso")
        assert(car.driver == nil and person.vehicle == nil)
        assert(not person:sit(weight)) -- não tem assento
        assert(person:sit(car) and car.driver == person and person.vehicle == car)
        assert(not weight:sit(car)) -- ocupado
        assert(not pcall(function() weight:drive(1) end))
        weight:join(nil, {type = "rope", max = 2, otherAnchor = vector.create(20, 6, 0)})
        assert(weight.Joint.type == "rope" and weight.Joint.max == 2)
        assert(not pcall(function() weight:join(weight) end))
        assert(not pcall(function() weight:join(nil, {nada = 1}) end))
        car:drive(1)
        wait(2)
        assert(car.position.z < -5 and vector.magnitude(person.position - car.position) < 2)
        assert(weight.position.y > 3.8 and world.find("bloco").position.y < 1)
        weight.Joint = nil
        car:drive()
        wait(3)
        assert(vector.magnitude(car.velocity) < 0.1 and weight.position.y < 1)
        person:standUp()
        assert(car.driver == nil and person.vehicle == nil)
        assert(person.position.x > car.position.x + 1) -- a parede está do outro lado
        entity.name = "ok"
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics, ScriptConfig{.folder = stage.folder, .seats = &seats});
    stage.physics->refresh();
    for (int i = 0; i < 320; ++i) {
        stage.scripts->step(1.0f / 60);
        stage.physics->step(1.0f / 60);
        seats.follow();
    }
    CHECK(stage.name(script) == "ok");
    stage.scripts.reset();
}

void reloading() {
    Stage stage;
    const Entity entity = stage.scripted("entity.name = 'antes' function onStep() entity.position += vector.one end");
    stage.start();
    stage.run(1);
    CHECK(!stage.scripts->reloadChanged());
    const auto change = [&](std::string_view text) {
        static int seconds = 0;
        stage.file("test0.luau", text);
        std::filesystem::last_write_time(stage.folder / "test0.luau",
                                         std::filesystem::file_time_type::clock::now() + std::chrono::seconds(++seconds));
        return stage.scripts->reloadChanged();
    };
    CHECK(!change("isto não compila"));
    stage.run(1);
    CHECK(stage.world.get<Transform>(entity).position.x == 2); // o antigo continua
    CHECK(change("entity.name = 'depois'"));
    stage.run(1);
    CHECK(stage.name(entity) == "depois" && stage.world.get<Transform>(entity).position.x == 2);

    stage.world.get<Script>(entity).asset = StringId("falta.luau"); // só registra o erro
    stage.run(2);
    stage.world.remove<Script>(entity);
    stage.run(1);
}

// Telas: cada pessoa com seus valores, e o clique volta para os scripts.
void screens() {
    Stage stage;
    std::filesystem::create_directories(stage.folder / "ui");
    writeTextFile(stage.folder / "ui" / "menu.json", "{}");
    const GuiLibrary library(stage.folder / "ui");
    GuiStore store(library);
    stage.file("game.luau", R"(
        ui.set("title", "Oi")
        function onPlayerJoin(player)
            ui.set("list", {{n = 1}, {n = 2}}, player)
            ui.show("menu", player)
            assert(ui.isOpen("menu", player) and not ui.isOpen("menu"))
            assert(not pcall(ui.show, "nada") and not pcall(ui.set, "a", print))
            assert(not pcall(ui.set, "a", 1, world.create({})))
            ui.set("letter", {text = string.rep("a", 5000)})
            assert(not pcall(ui.set, "letter", string.rep("a", 17000)))
            ui.set("letter", nil)
            assert(player.loading == false)
            player.name = tostring(player.eye.y + player.pointer.x)
        end
        function onClick(player, action, fields)
            player.name = `{action} {fields.nome}`
            ui.hide("menu", player)
            ui.set("title", nil)
        end
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics, ScriptConfig{stage.folder, "game.luau", {}, &store});
    const Entity player = stage.add();
    Controls& controls = stage.world.add<Controls>(player);
    controls.eye = {0, 5, 0};
    controls.pointer = {1, 0, 0};
    store.addPlayer(player.index);
    stage.run(1);
    stage.scripts->playerJoined(player);
    CHECK(stage.name(player) == "6" && store.shown("menu", player.index));
    CHECK(store.view(player.index).values.at("title") == Json("Oi"));
    CHECK(store.view(player.index).values.at("list") == Json::parse(R"([{"n": 1}, {"n": 2}])"));
    stage.scripts->clicked(player, "ok", Json::parse(R"({"nome": "Ana"})"));
    CHECK(stage.name(player) == "ok Ana" && !store.shown("menu", player.index));
    CHECK(!store.view(player.index).values.contains("title"));
}

// Tudo volta do disco como foi guardado.
void saving() {
    Stage stage;
    SaveStore saves;
    const Entity person = stage.add();
    stage.world.add<Controls>(person);
    saves.addPlayer(person.index, "abc");
    const Entity keeper = stage.scripted(R"(
        local player = world.players()[1]
        assert(save.get("x") == nil and save.get("x", player) == nil)
        local bag = {
            list = {10, 20, 30}, place = vector.create(1, 2.5, -3), big = 1700000000123, on = false,
            text = string.rep("a", 500), empty = {}, deep = {{name = "a"}, {name = "b"}},
        }
        save.set("bag", bag)
        bag.list[1] = 99 -- o guardado é uma cópia
        local back = save.get("bag")
        assert(type(back.list) == "table" and #back.list == 3 and back.list[1] == 10)
        assert(back.place == vector.create(1, 2.5, -3) and back.big == 1700000000123 and back.on == false)
        assert(#back.text == 500 and next(back.empty) == nil and back.deep[2].name == "b")
        back.list[4] = 40 -- e o lido pode mudar
        assert(#save.get("bag").list == 3)
        for _, bad in {0 / 0, entity, print, {[5] = 1}, {1, 2, x = 3}} do
            assert(not pcall(save.set, "bad", bad), "aceitou")
        end
        local circle = {}
        circle.me = circle
        assert(not pcall(save.set, "bad", circle) and save.get("bad") == nil)
        assert(not pcall(save.get, "x", entity)) -- não é jogador
        save.set("coins", 5, player)
        assert(save.get("coins", player) == 5 and save.get("coins") == nil)
        save.clear(player)
        assert(save.get("coins", player) == nil and save.get("bag"))
        save.set("bag", nil)
        assert(save.get("bag") == nil)
        entity.name = "certo"
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics, ScriptConfig{stage.folder, "", {}, nullptr, &saves});
    stage.run(1);
    CHECK(stage.name(keeper) == "certo");
    CHECK(scriptError("bom", "return 1").empty() && scriptError("ruim", "x x").starts_with("ruim:1"));
}

void particleBursts() {
    Stage stage;
    const Entity source = stage.scripted(R"(
        assert(not pcall(function() entity:burst() end)) -- sem Particles
        entity.Particles = {rate = 0, burst = 12}
        entity:burst()
        entity:burst()
        assert(entity.Particles.times == 2 and entity.Particles.burst == 12)
        entity.name = "certo"
    )");
    stage.start();
    stage.run(1);
    CHECK(stage.name(source) == "certo" && stage.world.get<Particles>(source).times == 2);
}

void animations() {
    Stage stage;
    const Entity person = stage.scripted(R"(
        entity:play("Wave", "Spine")
        entity:play("Hit")
        assert(entity.Animation.times == 2 and entity.Animation.part == "")
        local hat = world.create({Transform = {}})
        hat:attach(entity, "Head")
        assert(hat.Attachment.bone == "Head")
        assert(not pcall(function() hat:attach(hat) end))
        entity.name = "certo"
    )");
    stage.start();
    stage.run(1);
    CHECK(stage.name(person) == "certo" && stage.world.get<Animation>(person).action == StringId("Hit"));
    int held = 0;
    stage.world.each<const Attachment>([&](Entity, const Attachment& attachment) { held += attachment.owner == person; });
    CHECK(held == 1);
}

// Os scripts perguntam os nomes das partes de um modelo e onde cada uma está em um momento de uma animação.
void bodyParts() {
    Rig rig; // um braço erguido por uma animação, com a mão meio metro à frente
    rig.nodes = {{StringId("Arm"), -1, {.position = {0, 1, 0}}}, {StringId("Hand"), 0, {.position = {0, 0, 0.5f}}}};
    rig.clips.push_back({StringId("Raise"), 1, {{0, ClipTrack::Target::Position, false, {0, 1}, {{0, 1, 0, 0}, {0, 3, 0, 0}}}}});
    Stage stage;
    const Entity doll = stage.scripted(R"(
        local function near(a, b) return vector.magnitude(a - b) < 0.001 end
        local names = entity:parts()
        assert(#names == 2 and names[1] == "Arm" and names[2] == "Hand")
        local at, turn = entity:partAt("Hand")
        assert(near(at, vector.create(10.5, 0, 0)) and near(turn, vector.create(0, 90, 0)))
        assert(near(entity:partAt("Hand", "Raise"), at))
        assert(near(entity:partAt("Hand", "Raise", 0.5), vector.create(10.5, 1, 0)))
        assert(near(entity:partAt("Arm", "Raise", 9), vector.create(10, 2, 0)))
        assert(not pcall(function() entity:partAt("Foot") end))
        assert(not pcall(function() entity:partAt("Hand", "Nada") end))
        entity.Model.asset = "pedra.glb"
        assert(not pcall(function() entity:parts() end))
        entity.name = "certo"
    )");
    stage.world.get<Transform>(doll).position = {10, 0, 0};
    stage.world.add<Model>(doll, {.asset = StringId("doll.glb"), .offset = {0, -1, 0}, .rotation = fromEuler({0, 90, 0})});
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .rigs = [&](StringId asset) { return asset == StringId("doll.glb") ? &rig : nullptr; }});
    stage.run(1);
    CHECK(stage.name(doll) == "certo");
}

// Um script dá a pose inteira, por buffer, texto ou lista de números.
void givenPose() {
    Rig rig;
    rig.nodes = {{StringId("Arm"), -1, {.position = {0, 1, 0}}}, {StringId("Hand"), 0, {.position = {0, 0, 0.5f}}}};
    Stage stage;
    const Entity doll = stage.scripted(R"(
        local function near(a, b) return vector.magnitude(a - b) < 0.001 end
        local half = math.sqrt(0.5) -- um quarto de volta em torno de Y: +Z vai para +X
        local numbers = {0, half, 0, half, 0, 2, 0,   0, 0, 0, 1, 0, 0, 1}
        local data = buffer.create(#numbers * 4)
        for i, number in numbers do buffer.writef32(data, i * 4 - 4, number) end
        local function where(what, options)
            entity:pose(what, options)
            return (entity:partAt("Hand"))
        end
        assert(near(entity:partAt("Hand"), vector.create(10, 1, 0.5)))
        assert(near(where(data, {relative = true}), vector.create(11, 2, 0)))
        assert(near(where(buffer.tostring(data)), vector.create(10, 0, 1)))
        assert(near(where(numbers, {relative = true}), vector.create(11, 2, 0)))
        assert(near(where({0, half, 0, half, 0, 0, 0, 1}, {relative = true}), vector.create(10.5, 1, 0)))
        local sized = {0, 0, 0, 1, 0, 2, 0, 3, 3, 3,   0, 0, 0, 1, 0, 0, 1, 1, 1, 1} -- com o tamanho, que só relativa passa para a de baixo
        assert(near(where(sized), vector.create(10, 0, 1)) and near(where(sized, {relative = true}), vector.create(10, 2, 3)))
        local cut = entity.Pose.cut -- mudar de relativa para não relativa também troca de uma vez
        entity:pose(data, {relative = true})
        assert(entity.Pose.cut == cut and entity.Pose.relative)
        entity:pose(data, {relative = true, cut = true})
        assert(entity.Pose.cut == cut + 1)
        for _, wrong in {{1, 2, 3}, buffer.create(13), buffer.create(8), 5, {"a"}} do
            assert(not pcall(function() entity:pose(wrong) end))
        end
        buffer.writef32(data, 0, 0 / 0)
        assert(not pcall(function() entity:pose(data) end))
        assert(near(entity:partAt("Hand"), vector.create(11, 2, 0))) -- o que deu errado não muda nada
        entity:pose()
        assert(not entity.Pose and near(entity:partAt("Hand"), vector.create(10, 1, 0.5)))
        entity.name = "certo"
    )");
    stage.world.get<Transform>(doll).position = {10, 0, 0};
    stage.world.add<Model>(doll, {.asset = StringId("doll.glb")});
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .rigs = [&](StringId) { return &rig; }});
    stage.run(1);
    CHECK(stage.name(doll) == "certo");
}

// Um script dá o peso das formas e a cor das partes, em lista, buffer ou pelo nome.
void shapesAndTints() {
    Rig rig;
    rig.nodes = {{StringId("Arm"), -1, {}}, {StringId("Hand"), 0, {}}};
    rig.shapes = {{StringId("Smile"), 0}, {StringId("Blink"), 0.5f}, {StringId("Frown"), 0}};
    Stage stage;
    const Entity doll = stage.scripted(R"(
        local names = entity:shapes()
        assert(#names == 3 and names[2] == "Blink")
        entity:shape({Blink = 0.25, Smile = 1})
        entity:shape({}, {cut = true}) -- todas em zero
        assert(entity.Shapes.cut == 1)
        local weights = buffer.create(8)
        buffer.writef32(weights, 4, 0.75)
        entity:shape(weights)
        for _, wrong in {{1, 2, 3, 4}, {Nada = 1}, {Smile = "muito"}, {9}, buffer.create(5), 5} do
            assert(not pcall(function() entity:shape(wrong) end))
        end
        entity:tint({Hand = "#804020"})
        entity:tint({0xFFFFFF, 0x102030})
        for _, wrong in {{1}, {1, 2, 3}, {Nada = 1}, {Hand = "azul"}, {Hand = -1}, {1, 0x1000000}, buffer.create(7), 5} do
            assert(not pcall(function() entity:tint(wrong) end))
        end
        entity.name = "certo"
    )");
    stage.world.add<Model>(doll, {.asset = StringId("doll.glb")});
    const Entity plain = stage.scripted(R"(
        assert(#entity:shapes() == 0 and not pcall(function() entity:shape({1}) end)) -- não tem formas
        local colors = buffer.create(4)
        entity:tint(colors)
        assert(entity.Tints)
        entity:tint({0xFFFFFF}) -- branco é não ter cor própria
        assert(not entity.Tints)
        entity:tint({Box = 0})
        entity:tint()
        assert(not entity.Tints)
        entity.name = "certo"
    )");
    stage.world.add<Model>(plain, {.asset = StringId("box.glb")});
    Rig box;
    box.nodes = {{StringId("Box"), -1, {}}};
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .rigs = [&](StringId asset) { return asset == StringId("doll.glb") ? &rig : &box; }});
    stage.run(1);
    CHECK(stage.name(doll) == "certo" && stage.name(plain) == "certo");
    CHECK(stage.world.has<ScriptShapes>(doll) && stage.world.has<ScriptTints>(doll));
    if (!stage.world.has<ScriptShapes>(doll) || !stage.world.has<ScriptTints>(doll)) return;
    std::vector<float> weights(3);
    readShapes(rig, stage.world.get<ScriptShapes>(doll).weights.bytes(), weights);
    CHECK((weights == std::vector<float>{0, 0.75f, 0}));
    CHECK((readTints(stage.world.get<ScriptTints>(doll).colors.bytes(), 2) == std::vector<uint32_t>{kNoTint, 0x102030}));
}

// Os scripts leem arquivos da pasta assets e mandam dados binários para uma tela.
void filesAndBuffers() {
    Stage stage;
    std::filesystem::create_directories(stage.folder / "assets" / "data");
    writeTextFile(stage.folder / "assets" / "data" / "map.bin", std::string("ab\0c\xFF", 5));
    const Entity reader = stage.scripted(R"(
        local all = assets.read("data/map.bin")
        assert(buffer.len(all) == 5 and buffer.readu8(all, 2) == 0 and buffer.readu8(all, 4) == 255)
        assert(buffer.tostring(assets.read("data/map.bin", 1, 2)) == "b\0" and assets.size("data/map.bin") == 5)
        assert(buffer.len(assets.read("data/map.bin", 3, 100)) == 2 and buffer.len(assets.read("data/map.bin", 9)) == 0)
        assert(assets.size("nada.bin") == nil)
        for _, wrong in {"nada.bin", "../test0.luau", "/a", "C:/a", ""} do
            assert(not pcall(assets.read, wrong))
        end
        assert(not pcall(assets.read, "data/map.bin", -1))
        ui.set("list", all)
        ui.set("mine", all, entity)
        assert(not pcall(ui.set, "list", buffer.create(65 * 1024)))
        entity.name = "certo"
    )");
    stage.world.add<Controls>(reader);
    const GuiLibrary none("nada");
    GuiStore store(none);
    store.addPlayer(reader.index);
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .gui = &store, .assets = stage.folder / "assets"});
    stage.run(1);
    CHECK(stage.name(reader) == "certo");
    const GuiState seen = store.view(reader.index);
    CHECK(seen.values.at("list").string() == "YWIAY/8=" && seen.values.at("mine").string() == "YWIAY/8=");
}

void fallingAndBreaking() {
    Stage stage;
    const Entity person = stage.scripted(R"(
        assert(not pcall(function() entity:shatter() end)) -- sem Model
        entity.Ragdoll = {push = vector.create(1, 2, 3), part = "Head"}
        assert(entity.Ragdoll.push.y == 2 and entity.Ragdoll.part == "Head")
        entity.Ragdoll = nil
        assert(not entity.Ragdoll)
        entity.name = "certo"
    )");
    const Entity crate = stage.scripted(R"(
        entity.Model = {}
        entity:shatter()
        entity:shatter(vector.create(1, 2, 3), 9)
        function onShatter() entity.name = "adeus" end
    )");
    stage.start();
    stage.run(1);
    CHECK(stage.name(person) == "certo");
    const std::vector<ScriptBreak> breaks = stage.scripts->takeBreaks();
    CHECK(breaks.size() == 2 && stage.scripts->takeBreaks().empty());
    if (breaks.size() < 2) return;
    CHECK(breaks[0].entity == crate && !breaks[0].point);
    CHECK(breaks[1].point == Vec3(1, 2, 3) && breaks[1].force == 9);
    stage.scripts->shattered(crate);
    CHECK(stage.name(crate) == "adeus");
}

// Cópias de objetos reutilizáveis e troca de cena.
void objectsAndScenes() {
    Stage stage;
    ObjectLibrary objects;
    objects.set("lamp.json", R"({"version": 1, "entities": [{"components": {"Name": {"value": "poste"}, "Transform": {"scale": [2, 2, 2]}},
        "children": [{"components": {"Name": {"value": "braço"}, "Transform": {"position": [0, 1, 0]}},
                      "children": [{"components": {"Name": {"value": "luz"}, "Transform": {}, "Light": {}}}]}]}]})");
    stage.file("game.luau", R"(
        local starts = 0
        local report = world.find("relato")
        function onSceneStart(name)
            starts += 1
            report.name = name .. " " .. starts .. " " .. world.scene()
        end
        function onStep()
            if starts == 1 and world.time() > 0.5 then
                assert(not pcall(function() world.loadScene("nada.json") end))
                world.loadScene("b.json")
            end
        end
    )");
    const Entity report = stage.add();
    stage.world.get<Name>(report).value = StringId("relato");
    const Entity maker = stage.scripted(R"(
        assert(not pcall(function() world.create("nada.json") end))
        assert(not pcall(function() world.create("lamp.json", {Nada = {}}) end) and #world.findAll("poste") == 0)
        world.create("lamp.json")
        local lamp = world.create("lamp.json", {Transform = {position = vector.create(1, 2, 3)}, Name = {value = "meu"}})
        assert(lamp.scale.x == 2 and lamp.position.z == 3 and lamp.parent == nil)
        local light = lamp:child("luz")
        assert(light and light.Light and light.parent == lamp:child("braço") and light.parent.parent == lamp)
        assert(lamp:child("nada") == nil and light:child("luz") == nil and lamp:child("meu") == nil)
        light.Light.intensity = 9 -- tudo o que é criado vai pela rede
        lamp:destroy()
        assert(not light.alive and #world.findAll("poste") == 1)
        entity.name = "ok"
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .game = "game.luau", .objects = &objects, .scenes = {"a.json", "b.json"}});
    stage.scripts->sceneStarted("a.json");
    stage.run(20);
    CHECK(stage.name(maker) == "ok");
    CHECK(stage.name(report) == "a.json 1 a.json" && !stage.scripts->takeSceneRequest());
    size_t networked = 0;
    stage.world.each<const Networked, const Light>([&](Entity, const Networked&, const Light&) { ++networked; });
    CHECK(networked == 1);
    stage.run(20);
    CHECK(stage.scripts->takeSceneRequest() == "b.json" && !stage.scripts->takeSceneRequest());
    stage.scripts->sceneStarted("b.json");
    stage.run(1);
    CHECK(stage.name(report) == "b.json 2 b.json"); // o script da partida é o mesmo
}

} // namespace

void terrains() {
    Stage stage;
    registerTerrainComponents(stage.registry);
    const auto data = std::make_shared<TerrainData>(64, 2.0f);
    for (uint32_t z = 0; z < data->points(); ++z)
        for (uint32_t x = 0; x < data->points(); ++x) {
            data->height(x, z) = 3;
            data->ground(x, z) = {40, 200, 0, 0};
        }
    data->changed(data->whole());
    const Entity ground = stage.add({100, 1, 0});
    stage.world.add<Terrain>(ground).asset = StringId("plano.terrain");
    const Entity checker = stage.scripted(R"(
        local spot = world.terrainAt(vector.create(130, 50, 20))
        assert(spot.entity == world.with("Terrain")[1] and spot.height == 4 and spot.normal.y > 0.99 and spot.ground == 2)
        assert(world.terrainAt(vector.zero) == nil)
        entity.name = "certo"
    )");
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .terrains = [&](StringId asset) { return asset == StringId("plano.terrain") ? data : TerrainPtr(); }});
    stage.run(3);
    CHECK(stage.name(checker) == "certo");
}

// Blocos, quadros e o mouse no plano de um jogo 2D.
void flatGames() {
    Stage stage;
    register2dComponents(stage.registry);
    const auto map = std::make_shared<TileMapData>(10, 5, "blocos.png", 4, 4);
    map->setTile(2, 1, 3);
    map->setTile(4, 0, 5);
    map->setKind(5, TileKind::Platform);
    const Entity level = stage.add({100, 0, 0});
    stage.world.add<Tiles>(level).asset = StringId("fase.tiles");
    const Entity picture = stage.scripted(R"(
        entity.Sprite = {image = "a.png", columns = 4, frame = 1, frames = 4}
        entity:playFrames(5, 3)
        assert(entity.Sprite.frame == 5 and entity.Sprite.frames == 3 and not entity.Sprite.loop)
        local spot = world.tileAt(vector.create(102.5, 1.5, 7))
        assert(spot.entity == world.with("Tiles")[1] and spot.tile == 3 and spot.kind == "solid" and spot.x == 2 and spot.y == 1)
        assert(world.tileAt(vector.create(104.5, 0.5, 0)).kind == "platform")
        assert(world.tileAt(vector.create(103.5, 1.5, 0)) == nil and world.tileAt(vector.zero) == nil)
        assert(not pcall(function() world.with("Tiles")[1]:playFrames(1, 2) end))
        entity.name = "certo"
    )");
    const Entity person = stage.scripted(R"(
        entity.Sprite = {image = "a.png"}
        entity.SpriteGait = {idle = 1}
        entity:playFrames(9, 2)
        entity:playFrames(9, 2)
        local gait = entity.SpriteGait
        assert(gait.action == 9 and gait.actionFrames == 2 and gait.times == 2)
        function onStep()
            local at = entity.cursor
            entity.name = if at then `{math.round(at.x)} {math.round(at.y)} {math.round(at.z)}` else "fora"
        end
    )");
    stage.world.get<Transform>(person).position = {0, 0, 2};
    stage.world.add<Character>(person).flat = true;
    stage.world.add<Motion>(person);
    Controls controls;
    controls.eye = {5, 3, 40};
    controls.pointer = {0, 0, -1};
    stage.world.add<Controls>(person) = controls;
    stage.scripts.emplace(stage.world, stage.registry, *stage.physics,
                          ScriptConfig{.folder = stage.folder, .tiles = [&](StringId asset) { return asset == StringId("fase.tiles") ? map : TilesPtr(); }});
    stage.run(2);
    CHECK(stage.name(picture) == "certo");
    CHECK(stage.name(person) == "5 3 2");
    stage.world.get<Controls>(person).pointer = {0, 0, 1};
    stage.run(1);
    CHECK(stage.name(person) == "fora");
    stage.world.get<Character>(person).flat = false; // no chão, à altura dela
    stage.world.get<Controls>(person).pointer = normalize(Vec3{0, -3, -10});
    stage.run(1);
    CHECK(stage.name(person) == "5 0 30");
}

int main() {
    flatGames();
    terrains();
    objectsAndScenes();
    animations();
    bodyParts();
    givenPose();
    shapesAndTints();
    filesAndBuffers();
    fallingAndBreaking();
    particleBursts();
    saving();
    screens();
    values();
    mistakes();
    timing();
    limits();
    worldAccess();
    players();
    showing();
    walking();
    seatsAndJoints();
    reloading();
    return testResult();
}
