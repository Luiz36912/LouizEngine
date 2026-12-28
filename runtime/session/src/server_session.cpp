#include <session/server_session.h>

#include "messages.h"
#include "server_parts.h"

#include <engine/core/log.h>
#include <engine/gui/resolve.h>
#include <engine/scene/audience.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr uint32_t kMaxAllowance = kTickRate / 2; // tolera meio segundo de atraso na rede
constexpr size_t kMaxImpactSounds = 6; // por passo
constexpr float kHearingDistance = 60;
constexpr float kClicksPerSecond = 10, kClicksBurst = 20; // por pessoa
constexpr uint32_t kJoinTicks = 30 * kTickRate; // tempo para entrar depois de conectar: há a cena para carregar
constexpr net::Seconds kLoadingPatience = 30;   // calado, mas carregando

// A cena em que a partida começa.
const std::string& firstScene(const Game& game, const ServerOptions& options) {
    const std::string& name = options.scene.empty() ? game.scene : options.scene;
    if (!game.scenes.contains(name)) throw std::runtime_error(std::format("não existe a cena \"{}\" em scenes/", name));
    return name;
}

std::set<std::string> sceneNames(const Game& game) {
    std::set<std::string> names;
    for (const auto& [name, text] : game.scenes) names.insert(name);
    return names;
}

void checkBodies(World& world) {
    world.each<const Body>([&](Entity entity, const Body& body) {
        if (body.motion != StringId("static") && !world.has<Networked>(entity))
            log::warn("Entidade {}: corpo \"{}\" sem \"networked\" não se moverá para os jogadores", entity.index,
                      body.motion.text());
    });
    world.each<const Character>([&](Entity entity, const Character&) {
        if (!world.has<Networked>(entity)) log::warn("Entidade {}: Character sem \"networked\" não se moverá para os jogadores", entity.index);
    });
    world.each<const Breakable>([&](Entity entity, const Breakable&) {
        if (!world.has<Networked>(entity)) log::warn("Entidade {}: Breakable sem \"networked\" não se quebrará", entity.index);
    });
}

} // namespace

ServerSession::ServerSession(const Game& game, const ServerOptions& options)
    : registry_(createGameRegistry()), scenes_(game.scenes), objects_(game.objects), sceneName_(firstScene(game, options)),
      scene_(loadScene(registry_, scenes_.at(sceneName_), objects_)),
      physics_(scene_.world, PhysicsWorld::Mode::Simulate, collisionMeshes(game), terrainsOf(game), tilesOf(game)),
      screens_(game.root / "ui"), gui_(screens_), saves_(options.saves), walkers_(scene_.world, physics_), seats_(scene_.world, physics_),
      scripts_(scene_.world, registry_, physics_,
               {game.root / "scripts", game.script, game.actions, &gui_, &saves_, &walkers_, &seats_, &objects_, sceneNames(game),
                terrainsOf(game), tilesOf(game), rigsOf(game), options.online, game.root / "assets"}),
      playerComponents_(game.player), gameHash_(contentHash(game)), jump_(game.actionMask("jump")), use_(game.actionMask("use")), handbrake_(game.actionMask("handbrake")),
      replication_(scene_.world, registry_, scene_.networkedCount),
      parts_(std::make_unique<ServerParts>(scene_, registry_, scenes_, objects_, physics_, replication_,
                                           ServerParts::Hooks{.loaded = [this](Entity part) { scripts_.partLoaded(part); },
                                                              .unloading = [this](Entity part) { scripts_.partUnloading(part); }})),
      network_({.protocol = protocolHash(registry_),
                .maxPeers = options.maxPlayers,
                .maxPerAddress = options.maxPerAddress,
                .identity = options.identity,
                .password = crypto::passwordKey(options.password, game.id)}) {
    World trial; // um erro em game.json aparece já, e não quando alguém entrar
    addComponents(trial, trial.create());
    checkBodies(scene_.world);
    parts_->restart();
    physics_.setSight([this](Entity person, Entity body) { return sees(person, body); });
    scripts_.sceneStarted(sceneName_);
}

ServerSession::~ServerSession() = default;

void ServerSession::step(net::Seconds now) {
    ++tick_;
    for (auto& [peer, player] : players_) {
        // Sem comandos há tempo demais: continua caindo, em vez de ficar parado no ar.
        player.clicks = std::min(player.clicks + kClicksPerSecond / kTickRate, kClicksBurst);
        const bool lost = player.allowance == kMaxAllowance;
        if (!lost) ++player.allowance;
        if (scene_.world.has<Seated>(player.entity)) {
            if (lost) player.held = {};
        } else if (lost) {
            move(peer, player, {});
        }
    }
    for (const net::ServerEvent& event : network_.receive(now)) handle(event);
    std::erase_if(waiting_, [&](const auto& entry) { // ocuparia uma vaga sem jogar
        if (tick_ - entry.second < kJoinTicks) return false;
        network_.disconnect(entry.first);
        return true;
    });
    for (auto& [peer, player] : players_)
        if (scene_.world.has<Seated>(player.entity)) {
            ride(player);
        } else if (!player.queue.empty()) { // saiu do assento
            player.lastInput = player.received;
            player.queue.clear();
        }
    simulate();
    if (const auto next = scripts_.takeSceneRequest()) changeScene(*next);
    updateParts();
    waitForLoading();
    if (tick_ % kSnapshotInterval == 0) sendSnapshots(now);
    saves_.update(now);
    network_.flush(now);
}

void ServerSession::close() {
    while (!players_.empty()) leave(players_.begin()->first); // os scripts ainda podem guardar algo
    network_.close();
    saves_.flush();
}

void ServerSession::handle(const net::ServerEvent& event) {
    using Type = net::ServerEvent::Type;
    if (event.type == Type::Connected) {
        if (banned(event.peer)) return network_.disconnect(event.peer);
        waiting_[event.peer] = tick_;
        welcome(event.peer);
    } else if (event.type == Type::Disconnected) {
        waiting_.erase(event.peer);
        leave(event.peer);
    } else {
        ByteReader in(event.message);
        const auto type = static_cast<MessageType>(in.u8());
        const auto player = players_.find(event.peer);
        if (type == MessageType::Ready) {
            if (in.u32() != sceneNumber_) return; // mudou de novo: outro Welcome está a caminho
            const bool keepProgress = in.u8() != 0;
            if (player == players_.end()) join(event.peer, keepProgress);
            else if (!player->second.ready) enterScene(event.peer, player->second);
        }
        else if (type == MessageType::Input && player != players_.end() && player->second.ready) readInput(event.peer, player->second, in);
        else if (type == MessageType::PartReady && player != players_.end()) {
            if (in.u32() != sceneNumber_) return;
            const uint32_t part = in.u32(), order = in.u32();
            if (!in.failed()) parts_->ready(event.peer, part, order);
        }
        else if (type == MessageType::Click && player != players_.end()) readClick(player->second, in);
    }
}

void ServerSession::welcome(net::PeerId peer) {
    net::Connection* connection = network_.find(peer);
    if (!connection) return;
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::Welcome));
    out.u64(gameHash_);
    out.u32(sceneNumber_);
    out.text(sceneName_);
    connection->sendReliable(out.data());
}

void ServerSession::changeScene(const std::string& name) {
    std::vector<Entity> people;
    for (const auto& [peer, player] : players_) people.push_back(player.entity);
    try {
        const auto found = scenes_.find(name);
        if (found == scenes_.end()) throw std::runtime_error("não está em scenes/");
        replaceScene(registry_, found->second, objects_, scene_, people, [&](const Scene& next) { parts_->check(next); });
    } catch (const std::runtime_error& error) {
        log::error("A cena \"{}\" não abriu, e a partida continua na atual: {}", name, error.what());
        return;
    }
    World& world = scene_.world;
    for (const Entity person : people) seats_.forget(person);
    checkBodies(world);
    for (const Entity person : people) world.remove<Networked>(person); // os números são da cena anterior
    parts_->restart();
    for (const Entity person : people) world.add<Networked>(person);
    replication_.capture(tick_);

    sceneName_ = name;
    ++sceneNumber_;
    sceneTick_ = tick_;
    for (auto& [peer, player] : players_) {
        world.get<Transform>(player.entity).position = spawnPoint(player);
        world.get<Motion>(player.entity) = {};
        player.ready = false;
        player.queue.clear();
        welcome(peer);
    }
    for (auto& [peer, since] : waiting_) {
        since = tick_;
        welcome(peer);
    }
    physics_.refresh(); // os jogadores se movem antes do próximo passo da física
    scripts_.sceneStarted(name);
    log::info("Cena {}", name);
}

// O progresso desta pessoa. Uma conexão antiga dela que não responde mais dá lugar à nova. Se
// ainda estiver em jogo, é outra janela no mesmo computador: tem um progresso à parte.
std::string ServerSession::claimSave(const std::string& code) {
    for (uint32_t window = 1;; ++window) {
        const std::string key = window == 1 ? code : std::format("{}-{}", code, window);
        const auto owner = std::ranges::find(players_, key, [](const auto& entry) { return entry.second.saveKey; });
        if (owner == players_.end()) return key;
        if (owner->second.allowance < kMaxAllowance) continue;
        const net::PeerId old = owner->first;
        leave(old);
        network_.disconnect(old);
        return key;
    }
}

void ServerSession::setBanned(std::set<std::string> banned) {
    banned_ = std::move(banned);
    std::vector<net::PeerId> out;
    for (const auto& [peer, player] : players_)
        if (this->banned(peer)) out.push_back(peer);
    for (const net::PeerId peer : out) {
        leave(peer);
        network_.disconnect(peer);
    }
}

bool ServerSession::banned(net::PeerId peer) const {
    if (banned_.empty()) return false;
    const auto origin = network_.origin(peer);
    if (!origin) return false;
    const std::string address = origin->address.text();
    return banned_.contains(crypto::fingerprint(origin->identity)) || banned_.contains(address.substr(0, address.find(':')));
}

void ServerSession::join(net::PeerId peer, bool keepProgress) {
    const auto origin = network_.origin(peer);
    if (!origin) return; // saiu no mesmo instante
    if (banned(peer)) return network_.disconnect(peer); // entrou na lista enquanto conectava

    waiting_.erase(peer);
    const std::string code = crypto::fingerprint(origin->identity);
    const std::string saveKey = keepProgress ? claimSave(code) : std::string();
    const uint32_t number = nextPlayerNumber_++;
    World& world = scene_.world;
    const Entity entity = world.create();
    addComponents(world, entity);
    if (!world.has<Name>(entity)) world.add<Name>(entity, {StringId(std::format("Jogador {}", number))});
    world.add<Player>(entity, {number});
    world.add<Motion>(entity);
    world.add<Moving>(entity);
    world.add<Controls>(entity);
    world.add<Networked>(entity);
    PlayerState& player = players_[peer] = {};
    player.entity = entity;
    player.saveKey = saveKey;
    player.number = number;
    player.clicks = kClicksBurst;
    world.get<Transform>(entity).position = spawnPoint(player);
    replication_.addPeer(peer, entity);
    enterScene(peer, player);
    gui_.addPlayer(entity.index);
    saves_.addPlayer(entity.index, saveKey);
    // Quem administra o servidor precisa disto para banir; no jogo local não há endereço.
    log::info("Jogador {} entrou ({} na partida){}", number, players_.size(),
              origin->address.ip ? std::format(": {}, código {}", origin->address.text(), code) : "");
    scripts_.playerJoined(entity);
}

void ServerSession::enterScene(net::PeerId peer, PlayerState& player) {
    replication_.capture(tick_); // dá o número de rede
    player.ready = true;
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::Joined));
    out.u32(scene_.world.get<Networked>(player.entity).id);
    network_.find(peer)->sendReliable(out.data());
    updateParts(); // já com o que há em volta: ninguém começa no vazio
}

// Quem anda sozinho não é público de nada: esbarra em tudo.
bool ServerSession::sees(Entity person, Entity entity) const {
    return !scene_.world.has<Controls>(person) || (seenBy(scene_.world, entity, person) && !parts_->hides(entity, person));
}

// O mundo em volta de cada jogador.
void ServerSession::updateParts() {
    std::vector<ServerParts::Viewer> viewers;
    for (const auto& [peer, player] : players_)
        if (player.ready) viewers.push_back({peer, player.entity, worldTransform(scene_.world, player.entity).position});
    if (parts_->update(tick_, viewers)) physics_.refresh();
    for (const ServerParts::Order& order : parts_->takeOrders()) {
        net::Connection* connection = network_.find(order.peer);
        if (!connection) continue;
        ByteWriter out;
        out.u8(static_cast<uint8_t>(MessageType::Part));
        out.u32(sceneNumber_);
        out.u32(order.part);
        out.u32(order.tick);
        out.u8(order.load ? 1 : 0);
        out.u8(order.now ? 1 : 0);
        connection->sendReliable(out.data());
    }
}

// Enquanto lê uma cena, uma parte ou os modelos dela, um computador lento não manda nada: não é uma queda.
void ServerSession::waitForLoading() {
    const auto allow = [&](net::PeerId peer, bool loading) {
        if (net::Connection* connection = network_.find(peer)) connection->setPatience(loading ? kLoadingPatience : net::Connection::kUsualPatience);
    };
    for (const auto& [peer, since] : waiting_) allow(peer, true);
    for (const auto& [peer, player] : players_) allow(peer, !player.ready || parts_->loading(peer) || scene_.world.get<Controls>(player.entity).loading);
}

void ServerSession::addComponents(World& world, Entity entity) const {
    for (const std::string& name : playerComponents_.keys()) {
        const ComponentType* type = registry_.find(name);
        if (!type) throw std::runtime_error(std::format("game.json: player: componente desconhecido \"{}\"", name));
        try {
            type->loadJson(world, entity, playerComponents_.at(name));
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("game.json: player.{}.{}", name, error.what()));
        }
    }
    if (!world.has<Transform>(entity)) world.add<Transform>(entity);
    if (!world.has<Character>(entity)) world.add<Character>(entity);
    if (!world.has<CameraRig>(entity)) world.add<CameraRig>(entity);
    if (world.has<Body>(entity)) return;
    world.add<Body>(entity, bodyFor(world.get<Character>(entity), world.get<Transform>(entity).scale));
}

Vec3 ServerSession::spawnPoint(const PlayerState& player) {
    std::vector<Entity> points;
    scene_.world.each<const Spawn>([&](Entity entity, const Spawn&) { points.push_back(entity); });
    if (points.empty()) return {0, scene_.world.get<Character>(player.entity).height * 0.5f + 0.02f, 0};
    std::ranges::sort(points, {}, &Entity::index);
    return worldTransform(scene_.world, points[(player.number - 1) % points.size()]).position;
}

void ServerSession::leave(net::PeerId peer) {
    const auto player = players_.find(peer);
    if (player == players_.end()) return;
    const uint32_t number = player->second.number;
    scripts_.playerLeft(player->second.entity);
    gui_.removePlayer(player->second.entity.index);
    saves_.removePlayer(player->second.entity.index);
    seats_.forget(player->second.entity);
    destroyTree(scene_.world, player->second.entity);
    replication_.removePeer(peer);
    parts_->removePeer(peer);
    players_.erase(player);
    log::info("Jogador {} saiu ({} na partida)", number, players_.size());
}

void ServerSession::readInput(net::PeerId peer, PlayerState& player, ByteReader& in) {
    const uint32_t newest = in.u32();
    PlayerView view;
    for (Vec3* part : {&view.look, &view.eye, &view.pointer}) fields::read(in, *part);
    view.loading = in.u8() != 0;
    const uint32_t count = in.u8();
    if (count == 0 || count > kInputsPerMessage || newest < count) return;
    std::array<PlayerInput, kInputsPerMessage> inputs;
    for (uint32_t i = 0; i < count; ++i) {
        inputs[i].x = in.f32();
        inputs[i].z = in.f32();
        inputs[i].actions = in.u32();
        inputs[i].seated = in.u8() != 0;
        if (!std::isfinite(inputs[i].x) || !std::isfinite(inputs[i].z)) return;
    }
    const auto finite = [](Vec3 v) { return std::isfinite(dot(v, v)); };
    if (in.failed() || !finite(view.look) || !finite(view.eye) || !finite(view.pointer)) return;

    Controls& controls = scene_.world.get<Controls>(player.entity);
    if (newest > player.received) {
        const auto direction = [](Vec3 v) { return length(v) > 1e-3f ? normalize(v) : Vec3{0, 0, -1}; };
        controls.look = direction(view.look);
        controls.eye = view.eye;
        controls.pointer = direction(view.pointer);
        controls.loading = view.loading;
    }

    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t number = newest - count + 1 + i;
        if (number <= player.received) continue;
        player.received = number;
        if (player.allowance == 0) continue; // rápido demais: ignora e o cliente se corrige
        --player.allowance;
        if (scene_.world.has<Seated>(player.entity)) {
            player.queue.push_back({number, inputs[i]});
            continue;
        }
        player.lastInput = number;
        if (inputs[i].seated) inputs[i].x = inputs[i].z = 0; // de antes de sair do assento
        move(peer, player, inputs[i]);
    }
}

void ServerSession::readClick(PlayerState& player, ByteReader& in) {
    GuiClick click;
    click.screen = in.text();
    click.element = static_cast<uint16_t>(in.u32());
    click.action = in.text();
    const std::string fields = in.text();
    if (in.failed() || player.clicks < 1) return;
    player.clicks -= 1;
    if (!possibleClick(click, screens_, gui_.view(player.entity.index))) return; // a tela pode ter mudado agora
    try {
        click.fields = Json::parse(fields);
    } catch (const std::runtime_error&) {
        return;
    }
    scripts_.clicked(player.entity, click.action, click.fields);
}

bool ServerSession::reloadFiles() {
    const bool screens = screens_.refresh();
    return scripts_.reloadChanged() || screens;
}

// Guarda o comando para os scripts e atende a ação "use".
void ServerSession::press(PlayerState& player, const PlayerInput& input) {
    Controls& controls = scene_.world.get<Controls>(player.entity);
    const uint32_t pressed = input.actions & ~controls.down;
    controls.pressed |= pressed; // simulate() limpa
    controls.down = input.actions;
    controls.move = {input.x, 0, input.z};
    if (const float amount = length(controls.move); amount > 1 && !input.seated) controls.move = controls.move * (1 / amount);
    if (pressed & use_) seats_.use(player.entity);
}

// Um passo de quem está sentado.
void ServerSession::ride(PlayerState& player) {
    constexpr uint32_t kWatch = kTickRate; // passos observando a fila
    player.shortest = std::min(player.shortest, player.queue.size());
    if (++player.countdown >= kWatch) {
        for (size_t extra = player.shortest; extra > 1 && !player.queue.empty(); --extra) { // sobrou sempre: a rede não atrasa tanto
            press(player, player.queue.front().input);
            player.lastInput = player.queue.front().number;
            player.queue.pop_front();
        }
        player.countdown = 0;
        player.shortest = player.queue.size();
    }
    if (!player.queue.empty()) {
        player.held = player.queue.front().input;
        player.lastInput = player.queue.front().number;
        player.queue.pop_front();
        press(player, player.held);
    }
    World& world = scene_.world;
    const Seated* seated = world.find<Seated>(player.entity); // pode ter acabado de sair
    if (!seated) {
        player.held = {};
        return;
    }
    if (const Entity vehicle = Seats::vehicleOf(world, *seated); vehicle != Entity{}) physics_.drive(vehicle, pedalsOf(player.held, handbrake_));
}

void ServerSession::move(net::PeerId peer, PlayerState& player, PlayerInput input) {
    World& world = scene_.world;
    press(player, input);
    if (world.has<Seated>(player.entity)) return; // sentou agora
    Transform& transform = world.get<Transform>(player.entity);
    Motion& motion = world.get<Motion>(player.entity);

    if (world.has<Ragdoll>(player.entity)) input = {}; // caído, não anda
    const bool jump = (input.actions & jump_) != 0;
    for (const SoundEvent& sound :
         movePlayer(physics_, player.entity, world.get<Character>(player.entity), transform, motion, input, jump))
        sendSound(sound, peer); // o próprio jogador já ouviu, pela previsão
    world.add<Moving>(player.entity, movingOf(world.get<Character>(player.entity), input, motion));
    if (transform.position.y < scene_.settings.fallLimit) {
        transform.position = spawnPoint(player);
        motion = {};
    }
}

void ServerSession::simulate() {
    World& world = scene_.world;
    world.each<const Spin, Transform>([](Entity, const Spin& spin, Transform& transform) {
        transform.rotation = normalize(fromEuler(spin.degreesPerSecond * kTickSeconds) * transform.rotation);
    });
    const double time = (tick_ - sceneTick_) / double{kTickRate};
    world.each<const Slide, Transform>([&](Entity, const Slide& slide, Transform& transform) {
        if (slide.seconds <= 0) return;
        const auto progress = [&](double t) {
            return 0.5 - 0.5 * std::cos(t / slide.seconds * 2 * std::numbers::pi);
        };
        transform.position += slide.path * static_cast<float>(progress(time) - progress(time - 1.0 / kTickRate));
    });

    scripts_.step(kTickSeconds);
    moveWalkers();
    world.each<Controls>([](Entity, Controls& controls) { controls.pressed = 0; });
    physics_.step(kTickSeconds);
    updateDriving();
    seats_.follow();
    for (const Seats::Change& change : seats_.takeChanges()) scripts_.seated(change);
    for (const Entity entity : physics_.takeBroken()) scripts_.jointBroken(entity);
    world.each<Motion, Transform>([&](Entity, Motion& motion, Transform& transform) {
        if (motion.ride.platform != Entity{}) transform = physics_.carried(transform, motion.ride);
    });
    size_t sounds = 0;
    const std::vector<Contact> contacts = physics_.takeContacts();
    for (const Contact& contact : contacts) {
        if (!sees(contact.a, contact.b) || !sees(contact.b, contact.a)) continue;
        scripts_.touched(contact);
        const SoundEvent sound = impactSound(world, contact);
        if (sound.asset.empty() || sounds == kMaxImpactSounds) continue;
        sendSound(sound);
        ++sounds;
    }
    breakThings(contacts);
    for (const ScriptSound& sound : scripts_.takeSounds())
        sendSound({sound.asset, sound.position.value_or(Vec3{}), sound.volume, sound.position.has_value()}, 0, sound.listener);
    removeFallen();
}

void ServerSession::breakThings(std::span<const Contact> contacts) {
    World& world = scene_.world;
    struct Order {
        Entity entity;
        Vec3 point;
        float force = 0;
    };
    std::vector<Order> orders;
    constexpr float kFromSpeed = 0.35f; // da batida para os pedaços
    for (const Contact& contact : contacts) {
        if (contact.trigger) continue;
        for (const Entity entity : {contact.a, contact.b}) {
            const Breakable* breakable = world.find<Breakable>(entity);
            if (breakable && breakable->speed > 0 && contact.speed >= breakable->speed) orders.push_back({entity, contact.position, contact.speed * kFromSpeed});
        }
    }
    for (const ScriptBreak& order : scripts_.takeBreaks())
        if (world.has<Transform>(order.entity)) orders.push_back({order.entity, order.point.value_or(worldTransform(world, order.entity).position), order.force});
    for (const Order& order : orders) shatter(order.entity, order.point, order.force);

    std::erase_if(remains_, [&](const auto& entry) {
        if (world.alive(entry.first) && tick_ < entry.second) return false;
        world.destroy(entry.first);
        return true;
    });
}

// Sai do mundo já, com tudo que está nela. O que fica por um instante, sem corpo nem script, avisa os clientes.
void ServerSession::shatter(Entity entity, Vec3 point, float force) {
    World& world = scene_.world;
    if (!world.has<Networked>(entity) || !world.has<Model>(entity) || world.has<Controls>(entity)) return; // ou já se quebrou neste passo
    scripts_.shattered(entity);
    if (!world.alive(entity)) return;
    constexpr uint32_t kNotice = kTickRate; // passos
    const Entity remains = world.create();
    const Transform place = worldTransform(world, entity);
    const Breakable breakable = world.has<Breakable>(entity) ? world.get<Breakable>(entity) : Breakable{};
    world.add<Transform>(remains, place);
    world.add<Model>(remains, Model(world.get<Model>(entity)));
    if (const Material* material = world.find<Material>(entity)) world.add<Material>(remains, Material(*material));
    world.add<Breakable>(remains, breakable);
    world.add<Broken>(remains, {point, physics_.velocity(entity), force});
    world.add<Networked>(remains);
    remains_.emplace_back(remains, tick_ + kNotice);
    if (!breakable.sound.empty()) sendSound({breakable.sound, place.position, 1});
    destroyTree(world, entity);
}

// Para a aparência das rodas, em todos os computadores.
void ServerSession::updateDriving() {
    World& world = scene_.world;
    std::vector<std::pair<Entity, Driving>> changed;
    world.each<const Vehicle>([&](Entity entity, const Vehicle&) {
        const Driving now = physics_.driving(entity);
        const Driving* before = world.find<Driving>(entity);
        if (!before || !(*before == now)) changed.emplace_back(entity, now);
    });
    for (const auto& [entity, driving] : changed) world.add<Driving>(entity, driving);
}

// Os personagens que não são de ninguém seguem as mesmas regras dos jogadores.
void ServerSession::moveWalkers() {
    World& world = scene_.world;
    for (const Walkers::Step& step : walkers_.step(kTickSeconds)) {
        Character character = world.get<Character>(step.entity);
        character.steer = false; // a direção já vem pronta
        Motion& motion = world.get<Motion>(step.entity);
        const float scale = 1 / std::max(character.speed, 0.01f);
        PlayerInput input{step.velocity.x * scale, step.velocity.z * scale, 0};
        if (world.has<Ragdoll>(step.entity)) input = {};
        for (const SoundEvent& sound : movePlayer(physics_, step.entity, character, world.get<Transform>(step.entity), motion, input, false, step.ghost))
            sendSound(sound);
        const Moving moving = movingOf(character, input, motion);
        if (const Moving* before = world.find<Moving>(step.entity); !before || !(*before == moving)) world.add<Moving>(step.entity, moving);
    }
}

void ServerSession::removeFallen() {
    std::vector<Entity> fallen;
    scene_.world.each<const Character, const Transform>([&](Entity entity, const Character&, const Transform& transform) {
        if (transform.position.y < scene_.settings.fallLimit && !scene_.world.has<Controls>(entity)) fallen.push_back(entity);
    });
    scene_.world.each<const Body, const Transform>([&](Entity entity, const Body& body, const Transform& transform) {
        if (transform.position.y < scene_.settings.fallLimit && body.motion == StringId("dynamic")) fallen.push_back(entity);
    });
    for (const Entity entity : fallen) destroyTree(scene_.world, entity);
}

// Dá o número de rede de quem segura; o que estava preso a alguém que saiu some junto.
void ServerSession::updateAttachments() {
    World& world = scene_.world;
    std::vector<Entity> orphans;
    world.each<Attachment>([&](Entity entity, Attachment& attachment) {
        if (attachment.owner == Entity{}) return; // o pai na cena
        if (!world.alive(attachment.owner)) orphans.push_back(entity);
        else if (const Networked* networked = world.find<Networked>(attachment.owner)) attachment.target = networked->id;
    });
    for (const Entity entity : orphans)
        if (world.alive(entity)) destroyTree(world, entity);
    world.each<Joint>([&](Entity, Joint& joint) {
        const Networked* networked = world.alive(joint.with) ? world.find<Networked>(joint.with) : nullptr;
        joint.target = networked ? networked->id : 0;
    });
}

void ServerSession::sendSound(const SoundEvent& sound, net::PeerId except, std::optional<uint32_t> only) {
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::Sound));
    out.text(sound.asset.text());
    fields::write(out, sound.position);
    out.f32(sound.volume);
    out.u8(sound.placed ? 1 : 0);
    for (const auto& [peer, player] : players_) {
        if (peer == except || !player.ready || (only && player.entity.index != *only)) continue;
        const Vec3 listener = scene_.world.get<Transform>(player.entity).position;
        if (sound.placed && length(listener - sound.position) > kHearingDistance) continue;
        if (net::Connection* connection = network_.find(peer)) connection->sendUnreliable(out.data());
    }
}

void ServerSession::sendGui(net::Connection& connection, const PlayerState& player) {
    constexpr size_t kBusy = 200; // mensagens: com uma conexão lenta, vai só o valor mais novo, quando houver lugar
    if (connection.waiting() > kBusy) return;
    const Json changes = gui_.takeChanges(player.entity.index);
    if (changes.type() == Json::Type::Null) return;
    const std::string text = changes.dump();
    const auto bytes = std::as_bytes(std::span(text));
    for (size_t at = 0; at < bytes.size(); at += kGuiPiece) {
        ByteWriter out;
        out.u8(static_cast<uint8_t>(MessageType::Gui));
        out.u8(at + kGuiPiece >= bytes.size() ? 1 : 0);
        out.bytes(bytes.subspan(at, std::min(kGuiPiece, bytes.size() - at)));
        connection.sendReliable(out.data());
    }
}

void ServerSession::sendSnapshots(net::Seconds now) {
    updateAttachments();
    replication_.capture(tick_);
    for (auto& [peer, player] : players_) {
        net::Connection* connection = network_.find(peer);
        if (!connection) continue;
        for (const uint32_t tag : connection->takeDelivered()) replication_.delivered(peer, tag);
        sendGui(*connection, player);
        if (!player.ready) continue; // ainda está carregando a cena

        auto updates = replication_.collect(peer, now, kMaxUpdatesPerSnapshot, kMaxUpdateSize);
        if (updates.empty()) updates.emplace_back(); // o cabeçalho sempre vai: acerta relógio e personagem
        for (const auto& update : updates) {
            ByteWriter out;
            out.u8(static_cast<uint8_t>(MessageType::Snapshot));
            out.u32(sceneNumber_);
            out.u32(tick_);
            out.u32(player.lastInput);
            fields::save(out, scene_.world.get<Transform>(player.entity));
            const Motion& motion = scene_.world.get<Motion>(player.entity);
            fields::write(out, motion.velocity);
            fields::write(out, motion.grounded);
            // O jogador vê a plataforma com atraso: só a posição em relação a ela serve para ele.
            const Networked* platform = scene_.world.find<Networked>(motion.ride.platform);
            out.u32(platform ? platform->id : 0);
            if (platform) fields::save(out, carried(scene_.world.get<Transform>(player.entity), motion.ride.place, {}));
            const Seated* seated = scene_.world.find<Seated>(player.entity);
            const Entity vehicle = seated ? Seats::vehicleOf(scene_.world, *seated) : Entity{};
            const Networked* driven = scene_.world.alive(vehicle) ? scene_.world.find<Networked>(vehicle) : nullptr;
            const auto state = driven ? physics_.vehicleState(vehicle) : std::nullopt;
            out.u32(state ? driven->id : 0);
            if (state) write(out, *state);
            out.bytes(update.data.data());
            connection->sendUnreliable(out.data(), update.tag);
        }
    }
}

} // namespace eng
