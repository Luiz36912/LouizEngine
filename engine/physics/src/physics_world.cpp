#include <engine/physics/physics_world.h>

#include "bodies.h"
#include "joints.h"
#include "jolt.h"
#include "shapes.h"
#include "vehicles.h"

#include <engine/core/log.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kMaxBodies = 65536;
constexpr uint32_t kMaxPairs = 65536;
constexpr uint32_t kMaxContacts = 16384;
constexpr uint32_t kExtraBodies = 8192;
constexpr uint32_t kExtraPairs = 16384;
constexpr size_t kTempMemory = 16 << 20;
constexpr size_t kMaxReported = 256;  // contatos informados por passo
constexpr float kTeleport = 5;        // deslocamento por passo que não é movimento
constexpr float kPushStrength = 1500; // força máxima do personagem, em newtons
constexpr int kCalmSteps = 30;        // sem se mexer, para um corpo cinemático contar como parado
constexpr size_t kBatch = 64;
constexpr float kPlatformSlack = 0.1f; // quanto os pés já podem estar abaixo do topo de um bloco que só barra por cima
constexpr float kLight = 0.6f; // da massa do veículo previsto: até aqui, a previsão atravessa

// Uma vez por processo; a Jolt guarda seus tipos em variáveis globais.
void startLibrary() {
    static const bool started = [] {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = [](const char* format, ...) { log::warn("Jolt: {}", format); };
#ifdef JPH_ENABLE_ASSERTS
        JPH::AssertFailed = [](const char* expression, const char* message, const char* file, JPH::uint line) {
            log::error("Jolt {}:{}: {} {}", file, line, expression, message ? message : "");
            return true; // interrompe no depurador
        };
#endif
        JPH::Factory::sInstance = new JPH::Factory(); // vive até o fim do processo
        JPH::RegisterTypes();
        return true;
    }();
    static_cast<void>(started);
}

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return JPH::BroadPhaseLayer(static_cast<JPH::BroadPhaseLayer::Type>(layer == kMoving ? kMoving : kStill));
    }
};
class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override {
        return a == kMoving || b == JPH::BroadPhaseLayer(kMoving);
    }
};
class LayerVsLayer final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return (a == kMoving || b == kMoving) && a != kRays && b != kRays;
    }
};

// Consultas enxergam só o que barra.
class SolidExcept : public JPH::BodyFilter {
public:
    // unseen: a camada que esta consulta não enxerga. self: de quem ela parte, o dono do corpo ignorado; o que ele não vê também não conta.
    SolidExcept(JPH::BodyID ignored, JPH::ObjectLayer unseen, Entity self, const PhysicsWorld::Sight& sight)
        : ignored_(ignored), unseen_(unseen), self_(self), sight_(sight) {}
    bool ShouldCollide(const JPH::BodyID& body) const override { return body != ignored_; }
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        return !body.IsSensor() && body.GetObjectLayer() != unseen_ && (!sight_ || sight_(self_, unpack(body.GetUserData())));
    }

private:
    JPH::BodyID ignored_;
    JPH::ObjectLayer unseen_;
    Entity self_;
    const PhysicsWorld::Sight& sight_;
};

// O que barra um personagem que anda.
class WalkerFilter final : public SolidExcept {
public:
    WalkerFilter(JPH::BodyID own, Entity self, bool ghost, const World& world, const PhysicsWorld::Sight& sight)
        : SolidExcept(own, kRays, self, sight), ghost_(ghost), world_(world) {}
    bool ShouldCollideLocked(const JPH::Body& body) const override {
        const Character* other = world_.find<Character>(unpack(body.GetUserData()));
        return !(other && (ghost_ || other->ghost)) && SolidExcept::ShouldCollideLocked(body);
    }

private:
    bool ghost_;
    const World& world_;
};

class Passes final : public PassRules {
public:
    bool passes(const BodyRecord& a, const BodyRecord& b) const override {
        if ((a.vehicle && b.person) || (b.vehicle && a.person)) return true; // quem empurra a pessoa é moveCharacter()
        if (predicted == Entity{}) return false;
        if (b.entity == predicted) return ignored(b, a);
        return a.entity == predicted && ignored(a, b);
    }

    Entity predicted;            // só em Follow
    std::vector<Entity> linked;  // a ele, por juntas

private:
    bool ignored(const BodyRecord& vehicle, const BodyRecord& other) const {
        if (other.mass > 0 && !other.vehicle && other.mass < vehicle.mass * kLight) return true;
        return std::ranges::find(linked, other.entity) != linked.end();
    }
};

// O topo de uma parte de um corpo que só barra por cima; vazio se ela barra por todos os lados.
std::optional<float> platformTop(const JPH::Body& body, const JPH::SubShapeID& part) {
    if (body.GetShape()->GetSubShapeUserData(part) != kPlatformShape) return std::nullopt;
    JPH::SubShapeID rest;
    const JPH::TransformedShape shape = body.GetTransformedShape().GetSubShapeTransformedShape(part, rest);
    return shape.GetWorldSpaceBounds().mMax.GetY();
}

// O corpo está atravessando a plataforma de baixo para cima ou passa por baixo dela?
bool passesThrough(const JPH::Body& ground, const JPH::SubShapeID& part, const JPH::Body& other) {
    const std::optional<float> top = platformTop(ground, part);
    if (!top) return false;
    constexpr float kRising = 0.5f;
    constexpr float kDeep = 0.3f; // da altura do corpo: até aqui ele ainda volta para cima
    const float speed = other.GetLinearVelocity().GetY() - ground.GetLinearVelocity().GetY();
    if (speed > kRising) return true;
    const JPH::AABox box = other.GetWorldSpaceBounds();
    const float before = box.mMin.GetY() - std::min(speed, 0.0f) / 60; // um corpo rápido só é notado já dentro dela
    return before < *top - box.GetSize().GetY() * kDeep;
}

// Chamado por várias threads durante o passo.
class ContactRecorder final : public JPH::ContactListener {
public:
    ContactRecorder(const BodyTable& bodies, const PassRules& rules, bool record)
        : bodies_(bodies), rules_(rules), record_(record) {}

    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold,
                            JPH::ContactSettings& settings) override {
        applyRules(a, b, manifold, settings);
    }
    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override {
        if (!applyRules(a, b, manifold, settings) || !record_) return;
        const JPH::RVec3 point = manifold.GetWorldSpaceContactPointOn1(0);
        const float speed =
            (a.GetPointVelocity(point) - b.GetPointVelocity(point)).Dot(manifold.mWorldSpaceNormal);
        const Contact contact{unpack(a.GetUserData()), unpack(b.GetUserData()), fromJolt(JPH::Vec3(point)),
                              std::max(speed, 0.0f), a.IsSensor() || b.IsSensor()};
        const std::lock_guard lock(mutex_);
        if (contacts_.size() < kMaxReported) contacts_.push_back(contact);
    }
    std::vector<Contact> take() { return std::exchange(contacts_, {}); }

private:
    // false: é como se não se tocassem.
    bool applyRules(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) const {
        const BodyRecord* first = bodies_.of(a);
        const BodyRecord* second = bodies_.of(b);
        if (first && second && rules_.passes(*first, *second)) settings.mIsSensor = true;
        if (a.IsSensor() || b.IsSensor()) return true;
        if (!passesThrough(a, manifold.mSubShapeID1, b) && !passesThrough(b, manifold.mSubShapeID2, a)) return true;
        settings.mIsSensor = true;
        return false;
    }

    const BodyTable& bodies_;
    const PassRules& rules_;
    bool record_;
    std::mutex mutex_;
    std::vector<Contact> contacts_;
};

// A plataforma que já leva o personagem não o empurra também com a velocidade dela. E os blocos que só barram por
// cima não barram quem está abaixo deles.
class Passenger final : public JPH::CharacterContactListener {
public:
    explicit Passenger(const JPH::PhysicsSystem& system) : system_(system) {}

    JPH::BodyID platform;
    float feet = 0; // altura dos pés no começo do passo

    bool OnContactValidate(const JPH::CharacterVirtual*, const JPH::CharacterContact& contact) override {
        const JPH::Body* body = system_.GetBodyLockInterfaceNoLock().TryGetBody(contact.mBodyB);
        const std::optional<float> top = body ? platformTop(*body, contact.mSubShapeIDB) : std::nullopt;
        return !top || feet >= *top - kPlatformSlack;
    }

    void OnAdjustBodyVelocity(const JPH::CharacterVirtual*, const JPH::Body& body, JPH::Vec3& linear, JPH::Vec3& angular) override {
        if (body.GetID() == platform) linear = angular = JPH::Vec3::sZero();
    }

private:
    const JPH::PhysicsSystem& system_;
};

int workerCount() { // sobra processador para a imagem quando o jogo também é o servidor
    return static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 5u)) - 1;
}

} // namespace

struct PhysicsWorld::Impl {
    using Record = BodyRecord;

    World& world;
    Mode mode;
    Shapes shapes;
    TerrainSource terrains;
    TilesSource tiles;
    BroadPhaseLayers broadPhaseLayers;
    LayerVsBroadPhase layerVsBroadPhase;
    LayerVsLayer layerVsLayer;
    JPH::TempAllocatorImplWithMallocFallback temporary{kTempMemory};
    std::unique_ptr<JPH::JobSystem> jobs; // em Follow, só depois de predict()
    BodyTable table;
    std::vector<Record>& records = table.records; // por Entity::index
    Passes passes;
    ContactRecorder contacts;
    JPH::PhysicsSystem system; // destruído antes do que usa
    Joints joints{world, table, system};
    Vehicles vehicles{world, table, passes, system};

    std::vector<uint32_t> tracked; // índices em uso
    std::vector<JPH::BodyID> added;
    struct Push {
        Entity entity;
        Vec3 amount;
        bool impulse = false; // senão, velocidade
    };
    std::vector<Push> pushes; // à espera de o corpo ser criado
    std::vector<Box> stillChanges;
    bool watchStill = false; // alguém quer saber delas
    uint32_t stamp = 0;

    Sight sight; // vazia = todos esbarram em tudo
    CharacterShape characterShape;
    Passenger passenger{system}; // vive mais que o personagem
    JPH::Ref<JPH::CharacterVirtual> character;

    Impl(World& world_, Mode mode_, MeshSource meshes, TerrainSource terrains_, TilesSource tiles_)
        : world(world_), mode(mode_), shapes(std::move(meshes)), terrains(std::move(terrains_)), tiles(std::move(tiles_)),
          contacts(table, passes, mode_ == Mode::Simulate) {
        const bool simulate = mode == Mode::Simulate;
        const bool extra = mode == Mode::Extra;
        system.Init(extra ? kExtraBodies : kMaxBodies, 0, simulate ? kMaxPairs : extra ? kExtraPairs : 1024,
                    simulate ? kMaxContacts : extra ? kExtraPairs : 1024, broadPhaseLayers, layerVsBroadPhase, layerVsLayer);
        system.SetGravity({0, -25, 0});
        if (simulate) {
            jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                                              workerCount());
        }
        if (extra) jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        system.SetContactListener(&contacts);
    }

    JPH::BodyInterface& bodies() { return system.GetBodyInterface(); }

    const Record* find(Entity entity) const { return table.find(entity); }
    bool simulated(const Record& record) const { return mode != Mode::Follow || record.entity == passes.predicted; }

    void setStill(Record& record, bool still) {
        if (record.still == still || record.body.trigger || (still && world.has<Character>(record.entity))) return;
        record.still = still;
        if (still) {
            const JPH::AABox box = bodies().GetTransformedShape(record.id).GetWorldSpaceBounds();
            record.bounds = {fromJolt(box.mMin), fromJolt(box.mMax)};
        }
        if (watchStill) stillChanges.push_back(record.bounds);
    }

    void discard(Record& record) {
        if (record.id.IsInvalid()) return;
        setStill(record, false);
        joints.release(record.id);
        vehicles.release(record.id);
        bodies().RemoveBody(record.id);
        bodies().DestroyBody(record.id);
        record.id = JPH::BodyID();
    }

    // place muda para o do terreno, nas formas que ficam nele.
    ShapeOrigin originOf(World& from, Entity entity, const Body& body, Transform& place) const {
        const Model* model = from.find<Model>(entity);
        ShapeOrigin origin{.model = !body.mesh.empty() ? body.mesh : model ? model->asset : StringId()};
        if (onTerrain(body)) {
            const Entity ground = terrainOf(from, entity);
            if (ground != Entity{}) {
                place = {.position = terrainOrigin(from, ground)};
                if (terrains) origin.terrain = terrains(from.get<Terrain>(ground).asset);
            }
            if (const Plants* plants = from.find<Plants>(entity)) origin.plants = scatterRule(*plants);
        }
        if (const Tiles* grid = body.shape == StringId("tiles") ? from.find<Tiles>(entity) : nullptr) {
            if (tiles) origin.tiles = tiles(grid->asset);
            origin.tile = {grid->size, grid->size, grid->depth};
        }
        return origin;
    }

    // Iguala os corpos às entidades.
    void synchronize(float seconds) {
        ++stamp;
        added.clear();
        bool anySeated = false;
        bool anyLimp = false;
        world.each<const Ragdoll>([&](Entity, const Ragdoll&) { anyLimp = true; });
        world.each<const Seated>([&](Entity, const Seated&) { anySeated = true; });
        world.each<const Body, const Transform>([&](Entity entity, const Body& body, const Transform& local) {
            if (anySeated && world.has<Seated>(entity)) return; // não barra ninguém
            if (anyLimp && world.has<Ragdoll>(entity)) return;  // idem
            Transform place = world.has<Parent>(entity) ? worldTransform(world, entity) : local;
            const ShapeOrigin origin = originOf(world, entity, body, place);
            const uint64_t revision = origin.terrain ? origin.terrain->revision() : origin.tiles ? origin.tiles->revision() : 0;
            const Vehicle* vehicle = world.find<Vehicle>(entity);
            const Vec3 balance = vehicle ? vehicle->balance : Vec3{};
            if (entity.index >= records.size()) records.resize(entity.index + 1);
            Record& record = records[entity.index];
            const bool known = record.seen != 0;
            if (!known) tracked.push_back(entity.index);
            record.seen = stamp;
            if (known && record.entity == entity && record.body == body && record.model == origin.model &&
                record.ground == revision && record.plants == origin.plants && record.tile == origin.tile &&
                record.place.scale == place.scale && record.vehicle == (vehicle != nullptr) && record.balance == balance) {
                follow(record, place, seconds);
                return;
            }
            if (known) discard(record);
            record.entity = entity;
            record.body = body;
            record.model = origin.model;
            record.ground = revision;
            record.tile = origin.tile;
            record.plants = origin.plants;
            record.vehicle = vehicle != nullptr;
            record.balance = balance;
            record.person = world.has<Character>(entity);
            record.place = place;
            record.moving = false;
            record.calm = 0;
            create(record, origin);
        });
        std::erase_if(tracked, [&](uint32_t index) {
            Record& record = records[index];
            if (record.seen == stamp) return false;
            discard(record);
            record = {};
            return true;
        });
        insertAdded();
        if (mode != Mode::Follow) joints.synchronize();
        else findLinked();
        if (mode != Mode::Follow || passes.predicted != Entity{}) vehicles.synchronize(passes.predicted);
        for (const Push& push : pushes)
            if (find(push.entity)) apply(push);
        pushes.clear(); // quem ainda não tem corpo não vai ter
    }

    // Na previsão, o que está ligado ao veículo não o segura: um reboque parado seria uma âncora.
    void findLinked() {
        passes.linked.clear();
        if (passes.predicted == Entity{}) return;
        world.each<Joint>([&](Entity entity, Joint& joint) {
            if (!world.alive(joint.with) && joint.other.empty()) return;
            const Entity holder = [&] {
                Entity at = entity;
                for (const Parent* parent = world.find<Parent>(at); !world.has<Body>(at) && parent; parent = world.find<Parent>(at)) at = parent->entity;
                return at;
            }();
            joint.with = findOther(world, entity, joint);
            if (joint.with == passes.predicted) passes.linked.push_back(holder);
            else if (holder == passes.predicted && world.alive(joint.with)) passes.linked.push_back(joint.with);
        });
    }

    void apply(const Push& push) {
        const Record* record = find(push.entity);
        if (!record) pushes.push_back(push);
        else if (!record->dynamic) return;
        else if (push.impulse) bodies().AddImpulse(record->id, toJolt(push.amount));
        else bodies().SetLinearVelocity(record->id, toJolt(push.amount));
    }

    void follow(Record& record, const Transform& place, float seconds) {
        if (record.id.IsInvalid() || (mode == Mode::Follow && record.entity == passes.predicted)) return;
        if (place == record.place) {
            if (std::exchange(record.moving, false))
                bodies().SetLinearAndAngularVelocity(record.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
            if (record.calm < kCalmSteps && seconds > 0 && ++record.calm == kCalmSteps &&
                record.body.motion == StringId("kinematic"))
                setStill(record, true);
            return;
        }
        const JPH::Vec3 position = toJolt(place.position);
        const JPH::Quat rotation = toJolt(place.rotation).Normalized();
        const bool kinematic = bodies().GetMotionType(record.id) == JPH::EMotionType::Kinematic;
        const bool jumped = length(place.position - record.place.position) > kTeleport;
        const bool fixed = record.body.motion == StringId("static") ||
                           (mode == Mode::Follow && record.body.motion == StringId("dynamic"));
        record.place = place;
        record.calm = 0;
        setStill(record, false);
        if (kinematic && !jumped && seconds > 0 && passes.predicted == Entity{}) { // na previsão, os outros ficam parados
            bodies().MoveKinematic(record.id, position, rotation, seconds); // define a velocidade
            record.moving = true;
            if (mode != Mode::Follow) return; // o passo o leva até lá, empurrando o que houver
        }
        bodies().SetPositionAndRotation(record.id, position, rotation,
                                        mode == Mode::Follow ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
        if (fixed) setStill(record, true);
    }

    void create(Record& record, const ShapeOrigin& origin) {
        try {
            const Body& body = record.body;
            const bool still = body.motion == StringId("static");
            record.mass = 0;
            record.dynamic = body.motion == StringId("dynamic") && simulated(record);
            if (!still && body.motion != StringId("dynamic") && body.motion != StringId("kinematic"))
                throw std::runtime_error(std::format("movimento desconhecido \"{}\"", body.motion.text()));
            if (record.dynamic && world.has<Parent>(record.entity))
                throw std::runtime_error("um corpo \"dynamic\" não pode ter pai");
            const bool all = body.stops == StringId("all");
            if (!all && body.stops != StringId("bodies") && body.stops != StringId("rays"))
                throw std::runtime_error(std::format("stops desconhecido \"{}\"", body.stops.text()));
            if (!all && !still) throw std::runtime_error("só um corpo \"static\" pode escolher o que barra");
            if (!(body.mass >= 0 && body.friction >= 0 && body.bounce >= 0 && body.bounce <= 1))
                throw std::runtime_error("mass, friction ou bounce fora do intervalo");

            const JPH::EMotionType motion = still            ? JPH::EMotionType::Static
                                            : record.dynamic ? JPH::EMotionType::Dynamic
                                                             : JPH::EMotionType::Kinematic;
            JPH::ShapeRefC shape = shapes.create(body, origin, record.place.scale);
            if (!shape) return;
            if (body.motion == StringId("dynamic"))
                record.mass = body.mass > 0 ? body.mass : std::max(shape->GetVolume() * kDensity, 0.1f);
            if (record.balance != Vec3{}) shape = new JPH::OffsetCenterOfMassShape(shape, toJolt(record.balance));
            const Family* family = world.find<Family>(record.entity);
            JPH::BodyCreationSettings settings(shape,
                                               toJolt(record.place.position),
                                               toJolt(record.place.rotation).Normalized(), motion,
                                               !still                            ? kMoving
                                               : all                             ? kStill
                                               : body.stops == StringId("rays") ? kRays
                                                                                 : kClip);
            settings.mUserData = pack(record.entity);
            settings.mFriction = body.friction;
            settings.mRestitution = body.bounce;
            settings.mIsSensor = body.trigger;
            settings.mCollideKinematicVsNonDynamic = body.trigger; // percebe também personagens
            if (record.dynamic && body.flat) {
                settings.mAllowedDOFs = JPH::EAllowedDOFs::Plane2D;
                settings.mEnhancedInternalEdgeRemoval = true; // não tropeça entre um bloco e outro
            }
            if (record.dynamic) {
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = record.mass;
            }
            JPH::Body* created = bodies().CreateBody(settings);
            if (!created) throw std::runtime_error(std::format("limite de {} corpos atingido", system.GetMaxBodies()));
            record.id = created->GetID();
            if (family) created->SetCollisionGroup({joints.groupFilter(), family->id, record.id.GetIndex()});
            added.push_back(record.id);
            // No cliente e no editor os "dynamic" não chegam a repousar: contam desde já.
            if (still || (mode == Mode::Follow && body.motion == StringId("dynamic"))) setStill(record, true);
        } catch (const std::exception& error) {
            const Name* name = world.find<Name>(record.entity);
            log::warn("Entidade {} \"{}\" ficou sem colisão: {}", record.entity.index, name ? name->value.text() : "",
                      error.what());
        }
    }

    void insertAdded() {
        if (added.size() < kBatch) {
            for (const JPH::BodyID id : added) bodies().AddBody(id, JPH::EActivation::Activate);
            return;
        }
        const int count = static_cast<int>(added.size());
        const JPH::BodyInterface::AddState state = bodies().AddBodiesPrepare(added.data(), count);
        bodies().AddBodiesFinalize(added.data(), count, state, JPH::EActivation::Activate);
        if (added.size() * 2 > tracked.size()) system.OptimizeBroadPhase(); // uma cena inteira de uma vez
    }

    void writeTransforms(const JPH::BodyIDVector& active) {
        for (const JPH::BodyID id : active) {
            const Entity entity = unpack(bodies().GetUserData(id));
            Record& record = records[entity.index];
            Transform* transform = record.dynamic ? world.find<Transform>(entity) : nullptr;
            if (!transform) continue;
            setStill(record, !bodies().IsActive(id));
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies().GetPositionAndRotation(id, position, rotation);
            transform->position = fromJolt(JPH::Vec3(position));
            transform->rotation = fromJolt(rotation);
            record.place = *transform;
        }
    }

    // O corpo que leva quem está em cima dele. Outros personagens não levam.
    const Record* platform(Entity entity) const {
        const Record* record = find(entity);
        const bool carries = record && record->body.motion == StringId("kinematic") && !world.has<Character>(entity);
        return carries ? record : nullptr;
    }

    // Onde a plataforma estará, na velocidade em que vai.
    void advance(Transform& place, const Record& record, float seconds) {
        JPH::Vec3 linear;
        JPH::Vec3 angular;
        bodies().GetLinearAndAngularVelocity(record.id, linear, angular);
        place.position += fromJolt(linear) * seconds;
        const float turn = angular.Length();
        if (turn > 0) place.rotation = normalize(axisAngle(fromJolt(angular / turn), turn * seconds) * place.rotation);
    }

    // Só o que tem kStepDepth de fundo segura quem subiu: atrás de uma moldura vem logo a parede.
    bool onLedge(const JPH::BroadPhaseLayerFilter& broadPhase, const JPH::ObjectLayerFilter& layerFilter, const JPH::BodyFilter& solid) const {
        constexpr float kAbove = 0.03f, kBefore = 0.02f;
        const JPH::CharacterContact* support = nullptr;
        for (const JPH::CharacterContact& contact : character->GetActiveContacts())
            if (contact.mSurfaceNormal.GetY() >= std::cos(radians(kMaxSlope)) && (!support || contact.mDistance < support->mDistance)) support = &contact;
        if (!support) return false;
        JPH::Vec3 out(support->mPosition - character->GetPosition());
        out.SetY(0);
        if (out.Length() < kStepDepth) return false; // embaixo dele
        out = out.Normalized();
        const JPH::RRayCast ray(support->mPosition + JPH::Vec3::sAxisY() * kAbove - out * kBefore, out * (kBefore + kStepDepth));
        JPH::RayCastResult hit;
        return system.GetNarrowPhaseQuery().CastRay(ray, hit, broadPhase, layerFilter, solid);
    }

    // O que sobra de walk para quem está contra paredes: ao longo delas. Só conta como parede o que passa da altura de um degrau.
    // Em um canto, não sobra nada.
    JPH::Vec3 alongWalls(JPH::Vec3 walk, float seconds, const JPH::BroadPhaseLayerFilter& broadPhase, const JPH::ObjectLayerFilter& layerFilter, const JPH::BodyFilter& solid) const {
        constexpr float kAbove = 0.05f, kBefore = 0.05f, kDeep = 0.1f;
        const auto feet = character->GetPosition() - JPH::Vec3(0, characterShape.height * 0.5f, 0);
        for (int pass = 0; pass < 3; ++pass) {
            bool free = true;
            for (const JPH::CharacterContact& contact : character->GetActiveContacts()) {
                if (contact.mMotionTypeB != JPH::EMotionType::Static) continue;
                JPH::Vec3 out(contact.mContactNormal);
                if (std::abs(out.GetY()) > 0.3f) continue;
                out.SetY(0);
                out = out.Normalized();
                const float into = walk.Dot(out);
                if (into > -0.001f || contact.mDistance + into * seconds > 0) continue; // não chega a encostar neste passo
                JPH::RVec3 from = contact.mPosition;
                from.SetY(feet.GetY() + kStepHeight + kAbove);
                const JPH::RRayCast ray(from + out * kBefore, out * -(kBefore + kDeep));
                JPH::RayCastResult hit;
                if (!system.GetNarrowPhaseQuery().CastRay(ray, hit, broadPhase, layerFilter, solid)) continue;
                walk -= into * out;
                free = false;
            }
            if (free) return walk;
        }
        return JPH::Vec3::sZero();
    }

    JPH::CharacterVirtual& characterFor(const CharacterShape& shape) {
        if (character && shape.radius == characterShape.radius && shape.height == characterShape.height)
            return *character;
        characterShape = shape;
        const float cylinder = std::max(shape.height * 0.5f - shape.radius, 0.01f);
        JPH::CharacterVirtualSettings settings;
        settings.mShape = new JPH::CapsuleShape(cylinder, shape.radius);
        settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), cylinder); // só a ponta de baixo apoia
        settings.mMaxSlopeAngle = radians(kMaxSlope);
        settings.mMaxStrength = kPushStrength;
        character = new JPH::CharacterVirtual(&settings, JPH::RVec3::sZero(), JPH::Quat::sIdentity(), 0, &system);
        character->SetListener(&passenger);
        return *character;
    }
};

PhysicsWorld::PhysicsWorld(World& world, Mode mode, MeshSource meshes, TerrainSource terrains, TilesSource tiles) {
    startLibrary();
    impl_ = std::make_unique<Impl>(world, mode, std::move(meshes), std::move(terrains), std::move(tiles));
}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::setGravity(Vec3 gravity) { impl_->system.SetGravity(toJolt(gravity)); }

void PhysicsWorld::setSight(Sight sight) { impl_->sight = std::move(sight); }

void PhysicsWorld::step(float seconds) {
    impl_->synchronize(seconds);
    if (impl_->mode == Mode::Follow) return;
    impl_->vehicles.beforeStep(seconds);

    JPH::BodyIDVector active;
    impl_->system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
    const JPH::EPhysicsUpdateError error = impl_->system.Update(seconds, 1, &impl_->temporary, impl_->jobs.get());
    if (error != JPH::EPhysicsUpdateError::None) log::warn("Física: contatos demais no mesmo passo; alguns foram ignorados");
    impl_->joints.afterStep(seconds);
    impl_->writeTransforms(active); // inclui quem adormeceu agora
    impl_->system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
    impl_->writeTransforms(active); // e quem acordou
}

void PhysicsWorld::refresh() { impl_->synchronize(0); }

void PhysicsWorld::prepare(World& part) const {
    part.each<const Body, const Transform>([&](Entity entity, const Body& body, const Transform& local) {
        Transform place = part.has<Parent>(entity) ? worldTransform(part, entity) : local;
        try {
            impl_->shapes.prepare(body, impl_->originOf(part, entity, body, place), place.scale);
        } catch (const std::exception&) { // aparece ao criar o corpo
        }
    });
}

std::vector<Contact> PhysicsWorld::takeContacts() { return impl_->contacts.take(); }

std::optional<RayHit> PhysicsWorld::raycast(Vec3 from, Vec3 path, Entity ignore) const {
    const Impl::Record* ignored = impl_->find(ignore);
    const SolidExcept filter(ignored ? ignored->id : JPH::BodyID(), kClip, ignore, impl_->sight);
    const JPH::RRayCast ray(toJolt(from), toJolt(path));
    JPH::RayCastResult result;
    if (!impl_->system.GetNarrowPhaseQuery().CastRay(ray, result, {}, {}, filter)) return std::nullopt;

    const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    const JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
    if (!lock.Succeeded()) return std::nullopt;
    const JPH::Body& body = lock.GetBody();
    return RayHit{unpack(body.GetUserData()), fromJolt(JPH::Vec3(point)),
                  fromJolt(body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point)),
                  length(path) * result.mFraction};
}

std::vector<Entity> PhysicsWorld::bodiesIn(const Box& area) const {
    JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> found;
    impl_->system.GetBroadPhaseQuery().CollideAABox({toJolt(area.min), toJolt(area.max)}, found);
    std::vector<Entity> result;
    for (const JPH::BodyID id : found.mHits) {
        const Impl::Record* record = impl_->find(unpack(impl_->bodies().GetUserData(id)));
        if (record && !record->body.trigger) result.push_back(record->entity);
    }
    std::ranges::sort(result, {}, &Entity::index);
    return result;
}

CharacterState PhysicsWorld::moveCharacter(Entity self, const CharacterShape& shape, const CharacterState& from,
                                           const CharacterMove& move, float seconds) {
    JPH::PhysicsSystem& system = impl_->system;
    const Impl::Record* own = impl_->find(self);
    const Character* person = impl_->world.find<Character>(self);
    const bool ghost = move.ghost || (person && (person->ghost || person->flat)); // em fila, ninguém passaria
    const WalkerFilter bodyFilter(own ? own->id : JPH::BodyID(), self, ghost, impl_->world, impl_->sight);
    const auto broadPhaseFilter = system.GetDefaultBroadPhaseLayerFilter(kMoving);
    const auto layerFilter = system.GetDefaultLayerFilter(kMoving);
    const JPH::Vec3 gravity = system.GetGravity();
    const JPH::Vec3 up = JPH::Vec3::sAxisY();

    const Impl::Record* platform = impl_->platform(from.ride.platform);
    impl_->passenger.platform = platform ? platform->id : JPH::BodyID();
    impl_->passenger.feet = from.position.y - shape.height * 0.5f;
    JPH::CharacterVirtual& character = impl_->characterFor(shape);
    character.SetPosition(toJolt(from.position));
    character.SetLinearVelocity(toJolt(from.velocity));
    character.RefreshContacts(broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);

    using Ground = JPH::CharacterBase::EGroundState;
    const JPH::Vec3 ground = character.GetGroundVelocity();
    const bool supported =
        character.GetGroundState() == Ground::OnGround && from.velocity.y - ground.GetY() < 0.1f;
    const bool jump = supported && move.jumpSpeed > 0;
    JPH::Vec3 velocity = character.CancelVelocityTowardsSteepSlopes({move.walk.x, 0, move.walk.z});
    if (supported) velocity += ground + up * (jump ? move.jumpSpeed : 0.0f); // sem gravidade, não escorrega em rampas
    else velocity += up * from.velocity.y + gravity * seconds;
    if (jump && platform) velocity += impl_->bodies().GetPointVelocity(platform->id, character.GetPosition()); // o impulso dela
    character.SetLinearVelocity(velocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mWalkStairsStepUp = up * kStepHeight;
    settings.mStickToFloorStepDown = jump ? JPH::Vec3::sZero() : up * -kStepHeight; // desce degraus sem flutuar
    character.ExtendedUpdate(seconds, gravity, settings, broadPhaseFilter, layerFilter, bodyFilter, {},
                             impl_->temporary);
    // Rente a uma parede e contra um degrau, o degrau seria procurado para o lado da parede: de novo, agora ao longo dela.
    const auto gone = [&] {
        JPH::Vec3 path(character.GetPosition() - toJolt(from.position));
        path.SetY(0);
        return path;
    };
    const JPH::Vec3 walk(velocity.GetX(), 0, velocity.GetZ());
    if (supported && !jump && gone().Length() < walk.Length() * seconds * 0.25f) {
        const JPH::Vec3 along = impl_->alongWalls(walk, seconds, broadPhaseFilter, layerFilter, bodyFilter);
        if (along.Length() > walk.Length() * 0.05f && along.Length() < walk.Length() * 0.99f) {
            character.SetPosition(toJolt(from.position));
            character.SetLinearVelocity(along + up * velocity.GetY());
            character.RefreshContacts(broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);
            character.ExtendedUpdate(seconds, gravity, settings, broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);
        }
    }
    constexpr float kRise = 0.05f;
    if (!jump && character.GetPosition().GetY() - from.position.y > kRise && impl_->onLedge(broadPhaseFilter, layerFilter, bodyFilter)) {
        character.SetPosition(toJolt(from.position)); // de novo, sem subir
        character.SetLinearVelocity(velocity);
        character.RefreshContacts(broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);
        settings.mWalkStairsStepUp = JPH::Vec3::sZero();
        character.ExtendedUpdate(seconds, gravity, settings, broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);
    }
    if (velocity.GetY() <= 0 && character.GetGroundState() != Ground::OnGround) // pode ter parado rente ao chão
        character.RefreshContacts(broadPhaseFilter, layerFilter, bodyFilter, {}, impl_->temporary);

    CharacterState result;
    result.position = fromJolt(JPH::Vec3(character.GetPosition()));
    result.velocity = fromJolt(velocity);
    result.grounded = !jump && character.GetGroundState() == Ground::OnGround;
    if (result.grounded) {
        result.velocity.y = character.GetGroundVelocity().GetY();
        const Entity under = unpack(character.GetGroundUserData());
        if (const Impl::Record* below = impl_->platform(under)) {
            result.ride = {under, below->place};
            if (below != platform) impl_->advance(result.ride.place, *below, seconds); // ao pousar, foi empurrado por ela neste passo
            result.velocity.y = 0;
        }
    }
    else if (velocity.GetY() > 0) // bateu a cabeça: não continua subindo
        result.velocity.y = std::min(velocity.GetY(), (result.position.y - from.position.y) / seconds);
    return result;
}

Transform PhysicsWorld::carried(const Transform& rider, Ride& ride) const {
    const Impl::Record* platform = impl_->platform(ride.platform);
    if (!platform || length(platform->place.position - ride.place.position) > kTeleport) {
        ride = {};
        return rider;
    }
    const Transform from = std::exchange(ride.place, platform->place);
    return eng::carried(rider, from, platform->place);
}

std::optional<Transform> PhysicsWorld::platformPlace(Entity entity) const {
    const Impl::Record* record = impl_->platform(entity);
    return record ? std::optional(record->place) : std::nullopt;
}

Transform carried(const Transform& rider, const Transform& from, const Transform& to) {
    const Quat turn = normalize(to.rotation * inverse(from.rotation));
    const Vec3 front = rotate(turn, {0, 0, -1});
    const Quat upright = axisAngle({0, 1, 0}, std::atan2(-front.x, -front.z));
    return {to.position + rotate(turn, rider.position - from.position), normalize(upright * rider.rotation), rider.scale};
}

void PhysicsWorld::addImpulse(Entity entity, Vec3 impulse) { impl_->apply({entity, impulse, true}); }
void PhysicsWorld::setVelocity(Entity entity, Vec3 velocity) { impl_->apply({entity, velocity, false}); }

Vec3 PhysicsWorld::velocity(Entity entity) const {
    const Impl::Record* record = impl_->find(entity);
    if (record) return fromJolt(impl_->bodies().GetLinearVelocity(record->id));
    for (const Impl::Push& push : impl_->pushes)
        if (push.entity == entity && !push.impulse) return push.amount;
    return {};
}

void PhysicsWorld::still(const Box& area, const std::function<void(std::span<const Vec3> points, bool solid)>& use) const {
    const JPH::AABox box(toJolt(area.min), toJolt(area.max));
    JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> found;
    impl_->system.GetBroadPhaseQuery().CollideAABox(box, found);
    std::ranges::sort(found.mHits, {}, &JPH::BodyID::GetIndexAndSequenceNumber); // mesma ordem sempre
    std::vector<Vec3> points;
    for (const JPH::BodyID id : found.mHits) {
        const Entity entity = unpack(impl_->bodies().GetUserData(id));
        const Impl::Record* record = impl_->find(entity);
        if (!record || !record->still || record->body.stops == StringId("rays")) continue;
        points.clear();
        constexpr int kPerCall = 256;
        static_assert(kPerCall >= JPH::Shape::cGetTrianglesMinTrianglesRequested);
        std::array<JPH::Float3, size_t{kPerCall} * 3> corners;
        JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> shapes; // sem deslocamentos nem escalas por fora
        impl_->bodies().GetTransformedShape(id).CollectTransformedShapes(box, shapes);
        for (const JPH::TransformedShape& shape : shapes.mHits) {
            JPH::Shape::GetTrianglesContext context;
            shape.GetTrianglesStart(context, box, JPH::RVec3::sZero());
            while (const int count = shape.GetTrianglesNext(context, kPerCall, corners.data()))
                for (const JPH::Float3& corner : std::span(corners).first(static_cast<size_t>(count) * 3))
                    points.push_back({corner.x, corner.y, corner.z});
        }
        if (!points.empty()) use(points, (record->body.shape != StringId("model") && record->body.shape != StringId("terrain")) || record->body.motion == StringId("dynamic"));
    }
}

std::vector<Box> PhysicsWorld::takeStillChanges() {
    impl_->watchStill = true;
    return std::exchange(impl_->stillChanges, {});
}

bool PhysicsWorld::fits(const CharacterShape& shape, Vec3 position, Entity ignore) const {
    constexpr float kMargin = 0.03f; // encostar não conta
    const float radius = std::max(shape.radius - kMargin, 0.01f);
    const JPH::CapsuleShape capsule(std::max(shape.height * 0.5f - shape.radius, 0.01f), radius);
    const Impl::Record* ignored = impl_->find(ignore);
    const SolidExcept filter(ignored ? ignored->id : JPH::BodyID(), kRays, ignore, impl_->sight);
    JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
    impl_->system.GetNarrowPhaseQuery().CollideShape(&capsule, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(toJolt(position)), {},
                                                     JPH::RVec3::sZero(), hit, {}, {}, filter);
    return !hit.HadHit();
}

std::vector<Entity> PhysicsWorld::takeBroken() { return impl_->joints.takeBroken(); }
std::optional<float> PhysicsWorld::jointPosition(Entity holder) const { return impl_->joints.position(holder); }

void PhysicsWorld::drive(Entity vehicle, const Pedals& pedals) { impl_->vehicles.setPedals(vehicle, pedals); }
const Pedals* PhysicsWorld::pedals(Entity vehicle) const { return impl_->vehicles.pedals(vehicle); }
Driving PhysicsWorld::driving(Entity vehicle) const { return impl_->vehicles.driving(vehicle); }
std::optional<VehicleState> PhysicsWorld::vehicleState(Entity vehicle) const { return impl_->vehicles.state(vehicle); }
void PhysicsWorld::setVehicleState(Entity vehicle, const VehicleState& state) { impl_->vehicles.setState(vehicle, state); }

void PhysicsWorld::predict(Entity vehicle) {
    Impl& self = *impl_;
    if (self.mode != Mode::Follow || vehicle == self.passes.predicted) return;
    for (const Entity entity : {self.passes.predicted, vehicle}) { // o corpo muda de tipo
        if (!self.find(entity)) continue;
        Impl::Record& record = self.records[entity.index];
        self.discard(record);
        record.entity = {};
    }
    self.passes.predicted = vehicle;
    if (!self.jobs) self.jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
    self.synchronize(0);
}

Entity PhysicsWorld::predicted() const { return impl_->passes.predicted; }

void PhysicsWorld::advance(float seconds) {
    if (!impl_->find(impl_->passes.predicted)) return;
    impl_->vehicles.beforeStep(seconds);
    impl_->system.Update(seconds, 1, &impl_->temporary, impl_->jobs.get());
}

size_t PhysicsWorld::bodyCount() const { return impl_->system.GetNumBodies(); }
size_t PhysicsWorld::activeCount() const { return impl_->system.GetNumActiveBodies(JPH::EBodyType::RigidBody); }

} // namespace eng
