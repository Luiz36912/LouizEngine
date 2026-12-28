#include <session/client_session.h>

#include "driving.h"
#include "messages.h"

#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>
#include <engine/seating/seats.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {
constexpr double kInterpolationDelay = 2.5 * kSnapshotInterval; // ticks; tolera um envio perdido
constexpr size_t kMaxUnconfirmed = kTickRate * 2;
constexpr size_t kMaxSounds = 64;
constexpr size_t kMaxGuiChange = 32 * 1024 * 1024; // um servidor mal-intencionado não esgota a memória
constexpr float kMaxSmoothError = 3; // acima disto, corrige de uma vez
constexpr double kCorrectionRate = 12;  // por segundo
// Diferenças entre a previsão e o servidor que não valem uma correção.
constexpr float kSamePlace = 0.02f;
constexpr float kSameSpeed = 0.15f;
constexpr float kSameTurn = 0.01f; // seno de meio ângulo

Quat between(Quat from, Quat to) { return normalize(to * inverse(from)); }
float sine(Quat q) { return std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z); }

bool close(const VehicleState& a, const VehicleState& b) {
    return length(a.position - b.position) < kSamePlace && length(a.velocity - b.velocity) < kSameSpeed &&
           length(a.spin - b.spin) < kSameSpeed && sine(between(a.rotation, b.rotation)) < kSameTurn;
}
} // namespace

ClientSession::ClientSession(const Game& game, net::PacketIo& io, const net::Address& server, net::Seconds now,
                             const JoinOptions& options)
    : registry_(createGameRegistry()), scenes_(game.scenes), objects_(game.objects), sceneName_(game.scene),
      scene_(loadScene(registry_, scenes_.at(sceneName_), objects_)), gameHash_(contentHash(game)), keepProgress_(options.identity.has_value()), jump_(game.actionMask("jump")), handbrake_(game.actionMask("handbrake")),
      physics_(scene_.world, PhysicsWorld::Mode::Follow, collisionMeshes(game), terrainsOf(game), tilesOf(game)),
      replication_(scene_.world, registry_, kSnapshotInterval), network_(io, server,
               {.protocol = protocolHash(registry_),
                .identity = options.identity ? *options.identity : crypto::makeKeyPair(),
                .password = crypto::passwordKey(options.password, game.id),
                .expectedServer = options.expectedServer},
               now) {
    startParts();
}

void ClientSession::receive(net::Seconds now) {
    for (const net::Message& message : network_.receive(now)) handle(ByteReader(message), now);
    for (PartBuilder::Built& built : builder_.take()) enterPart(std::move(built));
}

void ClientSession::handle(ByteReader in, net::Seconds now) {
    switch (static_cast<MessageType>(in.u8())) {
    case MessageType::Welcome: {
        if (in.u64() != gameHash_) {
            failWith("as cenas ou as ações do jogo são diferentes das do servidor");
            return;
        }
        const uint32_t number = in.u32();
        const std::string name = in.text();
        if (in.failed() || !openScene(number, name)) return;
        ByteWriter out;
        out.u8(static_cast<uint8_t>(MessageType::Ready));
        out.u32(number);
        out.u8(keepProgress_ ? 1 : 0);
        network_.connection().sendReliable(out.data());
        return;
    }
    case MessageType::Joined:
        playerId_ = in.u32();
        replication_.setPredicted(playerId_);
        return;
    case MessageType::Snapshot: handleSnapshot(in, now); return;
    case MessageType::Part: handlePart(in); return;
    case MessageType::Sound: {
        SoundEvent sound{StringId(in.text()), {}, 0};
        fields::read(in, sound.position);
        sound.volume = in.f32();
        sound.placed = in.u8() != 0;
        if (!in.failed() && sounds_.size() < kMaxSounds) sounds_.push_back(sound);
        return;
    }
    case MessageType::Gui: {
        const bool last = in.u8() != 0;
        const auto piece = in.bytes(in.remaining());
        guiPieces_.append(reinterpret_cast<const char*>(piece.data()), piece.size());
        if (guiPieces_.size() > kMaxGuiChange) failWith("dados demais para as telas do jogo");
        if (!last || !error_.empty()) return;
        try {
            gui_.apply(Json::parse(std::exchange(guiPieces_, {})));
        } catch (const std::runtime_error&) {
            failWith("dados corrompidos recebidos do servidor");
        }
        return;
    }
    default: return;
    }
}

bool ClientSession::openScene(uint32_t number, const std::string& name) {
    const bool loaded = sceneNumber_ == 0 && name == sceneName_; // a do construtor
    sceneNumber_ = number;
    if (loaded) return true;
    stopDriving();
    const auto found = scenes_.find(name);
    try {
        if (found == scenes_.end()) throw std::runtime_error("não existe");
        builder_.forget();
        replaceScene(registry_, found->second, objects_, scene_);
        startParts();
    } catch (const std::runtime_error& error) {
        failWith("a cena " + name + " não abriu: " + error.what());
        return false;
    }
    sceneName_ = name;
    playerId_ = 0; // vem em Joined
    unconfirmed_.clear();
    predicted_.reset();
    motion_ = {};
    correction_ = {};
    sounds_.clear();
    return true;
}

// A cena é outra e está como no arquivo.
void ClientSession::startParts() {
    parts_.clear();
    std::vector<ReplicationClient::Range> ranges;
    for (PartPlan& plan : partFiles_.plan(scene_)) {
        ranges.push_back({plan.firstId, plan.count});
        parts_.push_back({.plan = std::move(plan), .tick = 0, .here = false, .entities = {}});
    }
    replication_.restart(std::move(ranges));
}

void ClientSession::handlePart(ByteReader& in) {
    if (in.u32() != sceneNumber_) return; // da cena anterior
    const uint32_t index = in.u32();
    const uint32_t tick = in.u32();
    const bool load = in.u8() != 0;
    const bool now = in.u8() != 0;
    if (in.failed() || index >= parts_.size()) return;
    Part& part = parts_[index];
    if (part.here) leavePart(index, tick);
    part.tick = load ? tick : 0;
    if (!load) return;
    PartBuilder::Job job{index, tick, part.plan};
    if (!now) return builder_.request(std::move(job));
    enterPart(builder_.build(job));
    physics_.refresh(); // o chão precisa estar aqui antes do próximo comando
}

void ClientSession::enterPart(PartBuilder::Built built) {
    if (built.part >= parts_.size() || parts_[built.part].tick != built.serial || parts_[built.part].here) return; // já não vale
    if (!built.error.empty()) return failWith("uma parte do mundo não abriu: " + built.error);
    Part& part = parts_[built.part];
    part.here = true;
    part.entities = adopt(world(), std::move(built.world));
    replication_.openPart(built.part, part.entities, part.tick);
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::PartReady));
    out.u32(sceneNumber_);
    out.u32(built.part);
    out.u32(part.tick);
    if (network_.state() == net::Client::State::Connected) network_.connection().sendReliable(out.data());
}

void ClientSession::leavePart(uint32_t index, uint32_t tick) {
    Part& part = parts_[index];
    part.here = false;
    destroyTrees(world(), part.entities);
    part.entities.clear();
    replication_.closePart(index, tick);
}

void ClientSession::click(const GuiClick& click) {
    if (network_.state() != net::Client::State::Connected) return;
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::Click));
    out.text(click.screen);
    out.u32(click.element);
    out.text(click.action);
    out.text(click.fields.dump());
    if (out.data().size() <= net::kMaxMessageSize) network_.connection().sendReliable(out.data());
    else log::warn("Clique \"{}\" ignorado: texto demais nos campos da tela", click.action);
}

void ClientSession::handleSnapshot(ByteReader& in, net::Seconds now) {
    if (in.u32() != sceneNumber_) return; // atrasado, da cena anterior
    const uint32_t tick = in.u32();
    const uint32_t confirmed = in.u32();
    Transform own;
    fields::load(in, own);
    Motion motion;
    fields::read(in, motion.velocity);
    fields::read(in, motion.grounded);
    if (const uint32_t platform = in.u32()) {
        Transform within;
        fields::load(in, within);
        const Entity entity = replication_.find(platform);
        if (const auto place = physics_.platformPlace(entity)) { // no lugar em que ela aparece aqui
            own = carried(within, {}, *place);
            motion.ride = {entity, *place};
        }
    }
    const uint32_t driven = in.u32();
    const VehicleState vehicle = driven ? readVehicle(in) : VehicleState{};
    if (in.failed()) return;

    const double offset = tick - now * kTickRate;
    if (!clockOffset_ || std::abs(offset - *clockOffset_) > kTickRate) clockOffset_ = offset;
    else *clockOffset_ += (offset - *clockOffset_) * 0.05;

    if (tick > newestTick_) {
        newestTick_ = tick;
        // Parte da posição oficial e refaz os comandos que o servidor ainda não viu.
        while (!unconfirmed_.empty() && unconfirmed_.front().number <= confirmed) unconfirmed_.pop_front();
        const std::optional<Transform> before = std::exchange(predicted_, own);
        motion_ = motion;
        for (const NumberedInput& pending : unconfirmed_) move(pending.input);
        if (driven) correctDrive(driven, vehicle, confirmed);
        else stopDriving();

        // A simulação já está certa; a imagem vai até ela sem salto.
        const Vec3 error = before ? before->position - predicted_->position : Vec3{};
        if (before && length(error) < kMaxSmoothError) {
            previous_.position = previous_.position - error;
            correction_ += error;
        } else { // primeira vez, ou renasceu em outro lugar
            previous_ = *predicted_;
            correction_ = {};
        }
    }
    const auto leaps = [&] {
        const Leap* leap = world().find<Leap>(player());
        return leap ? leap->count : 0;
    };
    const uint32_t before = leaps();
    if (!replication_.apply(in, tick)) return failWith("dados corrompidos recebidos do servidor");
    if (leaps() != before && predicted_) { // foi levado a outro lugar: a imagem não desliza até lá
        previous_ = *predicted_;
        correction_ = {};
    }
}

std::vector<SoundEvent> ClientSession::move(PlayerInput input) {
    const Character* character = world().find<Character>(player());
    if (!character || world().has<Seated>(player())) return {};
    if (input.seated) input.x = input.z = 0; // de antes de sair do assento
    if (world().has<Ragdoll>(player())) input = {};
    return movePlayer(physics_, player(), *character, *predicted_, motion_, input, (input.actions & jump_) != 0);
}

// O servidor disse onde o veículo estava depois do comando confirmed.
void ClientSession::correctDrive(uint32_t id, const VehicleState& state, uint32_t confirmed) {
    const Entity entity = replication_.find(id);
    if (!world().alive(entity) || !world().has<Vehicle>(entity)) return stopDriving();
    const bool fresh = !drive_ || drive_->vehicle != entity;
    if (fresh) {
        stopDriving();
        const Transform shown = world().get<Transform>(entity); // onde a rede o mostrava, um pouco atrás
        left_.reset();
        drive_.emplace();
        drive_->id = id;
        drive_->vehicle = entity;
        drive_->state.position = shown.position;
        drive_->state.rotation = shown.rotation;
        drive_->previous = shown.position;
        drive_->previousRotation = shown.rotation;
        physics_.predict(entity);
        replication_.setPredicted(playerId_, id);
    }
    Drive& drive = *drive_;
    while (!drive.steps.empty() && drive.steps.front().number < confirmed) drive.steps.pop_front();
    if (!drive.steps.empty() && drive.steps.front().number == confirmed && close(drive.steps.front().state, state)) return;

    // Parte do estado oficial e refaz os comandos que o servidor ainda não viu.
    const VehicleState before = drive.state;
    drive.steps.clear();
    physics_.setVehicleState(entity, state);
    drive.state = state;
    for (const NumberedInput& pending : unconfirmed_) stepDrive(pending.number, pending.input);

    const Vec3 error = before.position - drive.state.position;
    const Quat turn = between(drive.state.rotation, before.rotation);
    if (length(error) < kMaxSmoothError * (fresh ? 2 : 1)) { // a imagem vai até lá sem salto
        drive.previous = drive.previous - error;
        drive.previousRotation = normalize(inverse(turn) * drive.previousRotation);
        drive.correction += error;
        drive.rotationCorrection = normalize(turn * drive.rotationCorrection);
    } else {
        drive.previous = drive.state.position;
        drive.previousRotation = drive.state.rotation;
        drive.correction = {};
        drive.rotationCorrection = {};
    }
}

void ClientSession::stopDriving() {
    if (!drive_) return;
    if (const Transform* shown = world().find<Transform>(drive_->vehicle)) left_ = {drive_->vehicle, *shown, drive_->state.velocity, false, {}, {}};
    drive_.reset();
    physics_.predict({});
    replication_.setPredicted(playerId_);
}

void ClientSession::stepDrive(uint32_t number, const PlayerInput& input) {
    physics_.drive(drive_->vehicle, pedalsOf(input, handbrake_));
    physics_.advance(kTickSeconds);
    if (auto state = physics_.vehicleState(drive_->vehicle)) drive_->state = *std::move(state);
    drive_->steps.push_back({number, drive_->state});
}

void ClientSession::step(PlayerInput input, const PlayerView& view) {
    physics_.step(kTickSeconds); // acompanha as posições recebidas
    if (!joined() || !predicted_ || network_.state() != net::Client::State::Connected) return;
    predicted_ = physics_.carried(*predicted_, motion_.ride);
    previous_ = *predicted_;
    input.seated = seated();
    for (const SoundEvent& sound : move(input)) sounds_.push_back(sound);
    lastMove_ = input;
    unconfirmed_.push_back({++lastInput_, input});
    if (drive_ && !world().alive(drive_->vehicle)) stopDriving();
    if (drive_) {
        drive_->previous = drive_->state.position;
        drive_->previousRotation = drive_->state.rotation;
        stepDrive(lastInput_, input);
    }
    if (unconfirmed_.size() > kMaxUnconfirmed) unconfirmed_.pop_front();

    const size_t count = std::min(unconfirmed_.size(), kInputsPerMessage);
    ByteWriter out;
    out.u8(static_cast<uint8_t>(MessageType::Input));
    out.u32(lastInput_);
    for (const Vec3 part : {view.look, view.eye, view.pointer}) fields::write(out, part);
    out.u8(view.loading ? 1 : 0);
    out.u8(static_cast<uint8_t>(count));
    for (size_t i = unconfirmed_.size() - count; i < unconfirmed_.size(); ++i) {
        out.f32(unconfirmed_[i].input.x);
        out.f32(unconfirmed_[i].input.z);
        out.u32(unconfirmed_[i].input.actions);
        out.u8(unconfirmed_[i].input.seated ? 1 : 0);
    }
    network_.connection().sendUnreliable(out.data());
}

void ClientSession::present(net::Seconds now, float alpha) {
    if (clockOffset_) replication_.interpolate(now * kTickRate + *clockOffset_ - kInterpolationDelay);
    world().each<Attachment>([&](Entity, Attachment& attachment) {
        attachment.owner = attachment.target ? replication_.find(attachment.target) : Entity{};
    });
    world().each<Joint>([&](Entity entity, Joint& joint) {
        if (joint.target) joint.with = replication_.find(joint.target);
        else if (joint.type == StringId("rope")) joint.with = findOther(world(), entity, joint); // para desenhar
    });
    const net::Seconds elapsed = now - std::exchange(lastPresent_, now);
    presentDrive(alpha, static_cast<float>(elapsed));
    presentLeft(static_cast<float>(elapsed));
    presentSeated();
    const Transform* viewer = world().find<Transform>(player());
    poseWheels(world(), physics_, viewer ? viewer->position : Vec3{}, static_cast<float>(elapsed));
    if (!predicted_) return;
    correction_ = correction_ * static_cast<float>(std::exp(-kCorrectionRate * elapsed));
    if (Transform* shown = world().find<Transform>(player()); shown && !seated()) {
        *shown = *predicted_;
        shown->position = blend(previous_.position, predicted_->position, alpha) + correction_;
        shown->rotation = blend(previous_.rotation, predicted_->rotation, alpha);
        if (world().alive(motion_.ride.platform)) // que já andou desde o último passo
            *shown = carried(*shown, motion_.ride.place, worldTransform(world(), motion_.ride.platform));
        const Character* character = world().find<Character>(player());
        if (Moving* moving = world().find<Moving>(player()); moving && character) // antes de o servidor confirmar
            *moving = movingOf(*character, lastMove_, motion_);
    }
}

void ClientSession::presentDrive(float alpha, float seconds) {
    Transform* shown = drive_ ? world().find<Transform>(drive_->vehicle) : nullptr;
    if (!shown) return;
    Drive& drive = *drive_;
    const auto left = static_cast<float>(std::exp(-kCorrectionRate * seconds));
    drive.correction = drive.correction * left;
    drive.rotationCorrection = blend(Quat{}, drive.rotationCorrection, left);
    shown->position = blend(drive.previous, drive.state.position, alpha) + drive.correction;
    shown->rotation = normalize(drive.rotationCorrection * blend(drive.previousRotation, drive.state.rotation, alpha));
    world().add<Driving>(drive.vehicle, physics_.driving(drive.vehicle));
}

void ClientSession::presentLeft(float seconds) {
    constexpr float kRate = 2; // por segundo; mais depressa, o carro pareceria voltar de ré
    Transform* place = left_ ? world().find<Transform>(left_->vehicle) : nullptr;
    if (!place) return left_.reset();
    Left& left = *left_;
    if (place->position == left.shown.position && place->rotation == left.shown.rotation) return; // a rede ainda não o moveu
    float rest = std::exp(-kRate * seconds);
    if (!left.measured) {
        left.measured = true;
        rest = 1;
        left.offset = left.shown.position + left.velocity * seconds - place->position;
        left.turn = between(place->rotation, left.shown.rotation);
        if (length(left.offset) > kMaxSmoothError * 2) return left_.reset();
    }
    left.offset = left.offset * rest;
    left.turn = blend(Quat{}, left.turn, rest);
    if (length(left.offset) < 0.005f) return left_.reset();
    place->position += left.offset;
    place->rotation = normalize(left.turn * place->rotation);
    left.shown = *place;
}

// Cada pessoa sentada fica exatamente no assento, onde ele aparece neste quadro.
void ClientSession::presentSeated() {
    world().each<Seated, Transform>([&](Entity, Seated& seated, Transform& transform) {
        seated.carrier = seated.target ? replication_.find(seated.target) : Entity{};
        if (seated.target && !world().alive(seated.carrier)) return; // ainda não chegou
        transform = seatedPlace(seated.target ? worldTransform(world(), seated.carrier) : Transform{}, seated, transform.scale);
    });
}

std::vector<SoundEvent> ClientSession::takeSounds() { return std::exchange(sounds_, {}); }

Entity ClientSession::player() const { return playerId_ ? replication_.find(playerId_) : Entity{}; }

net::Seconds ClientSession::roundTrip() {
    return network_.state() == net::Client::State::Connected ? network_.connection().roundTrip() : 0;
}

void ClientSession::failWith(std::string reason) {
    error_ = std::move(reason);
    network_.close();
}

} // namespace eng
