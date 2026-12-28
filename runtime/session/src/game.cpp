#include <session/game.h>

#include <engine/assets/glb.h>
#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/gui/library.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>
#include <engine/script/script.h>
#include <engine/streaming/parts.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace eng {
namespace {
constexpr uint32_t kProtocolVersion = 16; // aumente ao mudar o formato das mensagens
constexpr float kLoudFall = 6;           // velocidade a partir da qual o pouso faz barulho
constexpr float kLoudImpact = 2;

float yawOf(Quat rotation) {
    const Vec3 forward = rotate(rotation, {0, 0, -1});
    return std::atan2(-forward.x, -forward.z);
}
// Gira aos poucos até a frente (-Z) apontar para o movimento.
Quat turnTowards(Quat rotation, float x, float z, float turnSpeed) {
    const float current = yawOf(rotation);
    float turn = std::remainder(std::atan2(-x, -z) - current, 2 * std::numbers::pi_v<float>);
    if (turnSpeed > 0) {
        const float limit = radians(turnSpeed) * kTickSeconds;
        turn = std::clamp(turn, -limit, limit);
    }
    return axisAngle({0, 1, 0}, current + turn);
}
// Sem "id" em game.json, o nome vira um: "Torre 2" -> "torre-2".
std::string idFromName(std::string_view name) {
    std::string id;
    for (const char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) id += c;
        else if (c >= 'A' && c <= 'Z') id += static_cast<char>(c - 'A' + 'a');
        else if (!id.empty() && id.back() != '-') id += '-';
    }
    while (!id.empty() && id.back() == '-') id.pop_back();
    return id.empty() ? "jogo" : id;
}
} // namespace

Moving movingOf(const Character& character, const PlayerInput& input, const Motion& motion) {
    constexpr float kSteps = 4; // por unidade: muda pouco, para não ocupar a rede
    float speed = std::min(std::hypot(input.x, character.flat ? 0 : input.z), 1.0f) * character.speed;
    if (character.steer) // girando no lugar, os pés também andam
        speed = std::max(std::min(std::abs(input.z), 1.0f) * character.speed,
                         std::min(std::abs(input.x), 1.0f) * character.radius * radians(character.turnSpeed));
    return {std::round(speed * kSteps) / kSteps, motion.grounded, false};
}

std::vector<SoundEvent> movePlayer(PhysicsWorld& physics, Entity self, const Character& character,
                                   Transform& transform, Motion& motion, PlayerInput input, bool jump,
                                   bool ghost) {
    if (character.flat) input.z = 0;
    if (character.steer) {
        const float yaw = yawOf(transform.rotation) - std::clamp(input.x, -1.0f, 1.0f) * radians(character.turnSpeed) * kTickSeconds;
        const float ahead = std::clamp(input.z, -1.0f, 1.0f);
        transform.rotation = axisAngle({0, 1, 0}, yaw);
        input.x = -std::sin(yaw) * ahead;
        input.z = -std::cos(yaw) * ahead;
    }
    const float amount = std::hypot(input.x, input.z);
    const float speed = amount > 1 ? character.speed / amount : character.speed;
    const CharacterMove move{{input.x * speed, 0, input.z * speed}, jump ? character.jumpSpeed : 0, ghost};
    const float radius = std::clamp(character.radius, 0.05f, 50.0f);
    const CharacterShape shape{radius, std::clamp(character.height, radius * 2, 200.0f)};
    const CharacterState before{transform.position, motion.velocity, motion.grounded, motion.ride};
    const CharacterState after = physics.moveCharacter(self, shape, before, move, kTickSeconds);
    const float depth = transform.position.z;
    transform.position = after.position;
    if (character.flat) transform.position.z = depth; // nada o tira do plano
    motion = {after.velocity, after.grounded, after.ride};
    if (amount > 0.001f && character.speed > 0 && !character.steer) transform.rotation = turnTowards(transform.rotation, input.x, input.z, character.turnSpeed);

    std::vector<SoundEvent> sounds;
    if (before.grounded && !after.grounded && jump && after.velocity.y > 0 && !character.jumpSound.empty())
        sounds.push_back({character.jumpSound, after.position, 0.5f});
    if (!before.grounded && after.grounded && before.velocity.y < -kLoudFall && !character.landSound.empty())
        sounds.push_back({character.landSound, after.position, std::min(-before.velocity.y / 20, 1.0f)});
    return sounds;
}

SoundEvent impactSound(const World& world, const Contact& contact) {
    if (contact.trigger || contact.speed < kLoudImpact) return {};
    for (const Entity entity : {contact.a, contact.b})
        if (const Body* body = world.find<Body>(entity); body && !body->hitSound.empty())
            return {body->hitSound, contact.position, std::min(contact.speed / 15, 1.0f)};
    return {};
}

Registry createGameRegistry() {
    Registry registry;
    registerSceneComponents(registry);
    registerPhysicsComponents(registry);
    registerTerrainComponents(registry);
    register2dComponents(registry);
    registerScriptComponents(registry);
    registry.add<Spin>("Spin");
    registry.add<Slide>("Slide");
    registry.add<Spawn>("Spawn");
    registry.add<Player>("Player");
    registry.add<CameraRig>("Camera");
    registerStreamingComponents(registry);
    return registry;
}

uint64_t protocolHash(const Registry& registry) {
    return registry.schemaHash() * 31 + uint64_t{kProtocolVersion} * 1'000'003 + kTickRate * 101 + kSnapshotInterval;
}

uint32_t Game::actionMask(std::string_view action) const {
    const auto found = std::ranges::find(actions, action);
    return found == actions.end() ? 0 : 1u << (found - actions.begin());
}

uint64_t discoveryHash(const Game& game) { return hashText(game.id, protocolHash(createGameRegistry())); }

uint64_t contentHash(const Game& game) {
    uint64_t hash = (game.rulesHash * 31 + game.objects.hash()) * 31 + game.terrains.hash() * 31 + game.tiles.hash();
    for (const auto& [name, text] : game.scenes) hash = hashText(name, hash * 31 + sceneHash(text));
    return hash;
}

Game loadGame(const std::filesystem::path& root) {
    const auto read = [&](const char* name) {
        const std::filesystem::path file = root / name;
        try {
            return Json::parse(readTextFile(file));
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("{}: {}", toUtf8(file), error.what()));
        }
    };
    const Json json = read("game.json");
    const Json input = read("input.json");
    try {
        Game game;
        game.root = root;
        game.name = json.at("name").string();
        const Json* id = json.find("id");
        game.id = id ? id->string() : idFromName(game.name);
        if (id && idFromName(game.id) != game.id)
            throw std::runtime_error("game.json: \"id\" só pode ter letras minúsculas, números e \"-\"");
        if (const Json* multiplayer = json.find("multiplayer")) game.multiplayer = multiplayer->boolean();
        if (const Json* most = json.find("maxPlayers")) game.maxPlayers = std::clamp(most->unsignedInteger(), 1u, 1000u);
        if (const Json* varied = json.find("variedSounds")) game.variedSounds = varied->boolean();
        for (const std::string& scene : filesIn(root / "scenes", ".json"))
            game.scenes[scene] = readTextFile(root / "scenes" / fromUtf8(scene));
        constexpr std::string_view kFolder = "scenes/";
        const std::string& first = json.at("scene").string();
        if (first.starts_with(kFolder)) game.scene = first.substr(kFolder.size());
        if (!game.scenes.contains(game.scene))
            throw std::runtime_error(std::format("game.json: não existe a cena \"{}\"; use um arquivo de scenes/", first));
        game.objects = ObjectLibrary(root / "objects");
        game.terrains = TerrainLibrary(root / "assets");
        game.tiles = TilesLibrary(root / "assets");
        if (const Json* script = json.find("script")) game.script = script->string();
        if (const Json* player = json.find("player")) game.player = *player;
        game.actions = input.at("actions").keys();
        if (game.actions.size() > 32) throw std::runtime_error("input.json: no máximo 32 ações");
        for (const std::string& action : game.actions) game.rulesHash = hashText(action, game.rulesHash + 1);
        // O servidor confere os cliques nas telas dele.
        for (const GuiScreen& screen : GuiLibrary(root / "ui").screens())
            game.rulesHash = hashText(readTextFile(root / "ui" / fromUtf8(screen.name + ".json")), game.rulesHash + 1);
        return game;
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::format("{}: {}", toUtf8(root), error.what()));
    }
}

TerrainSource terrainsOf(const Game& game) {
    return [terrains = game.terrains](StringId asset) { return terrains.find(asset); };
}

TilesSource tilesOf(const Game& game) {
    return [tiles = game.tiles](StringId asset) { return tiles.find(asset); };
}

RigSource rigsOf(const Game& game) {
    return [rigs = std::make_shared<RigLibrary>(game.root / "assets")](StringId asset) { return rigs->find(asset); };
}

void removeSpawns(World& part) {
    std::vector<Entity> found;
    part.each<const Spawn>([&](Entity entity, const Spawn&) { found.push_back(entity); });
    for (const Entity entity : found) part.remove<Spawn>(entity);
}

PhysicsWorld::MeshSource collisionMeshes(const Game& game) {
    return [assets = game.root / "assets"](StringId asset) {
        if (asset == StringId("cube")) return makeCube();
        MeshData all; // todas as partes do modelo juntas
        const ModelData model = loadGlb(readFile(resolveInside(assets, asset.text())));
        for (const ModelPart& part : model.parts) {
            const MeshData mesh = restMesh(model, part);
            const auto first = static_cast<uint32_t>(all.vertices.size());
            all.vertices.insert(all.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
            for (const uint32_t index : mesh.indices) all.indices.push_back(first + index);
        }
        return all;
    };
}

} // namespace eng
