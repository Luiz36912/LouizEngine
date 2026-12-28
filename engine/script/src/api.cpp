#include "api.h"

#include "values.h"

#include <engine/animation/pose.h>
#include <engine/animation/pose_data.h>
#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/physics/character.h>
#include <engine/scene/audience.h>
#include <engine/scene/components.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene/scene.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace eng::script {
namespace {

template <class... Args>
[[noreturn]] void fail(std::format_string<Args...> format, Args&&... args) {
    throw std::runtime_error(std::format(format, std::forward<Args>(args)...));
}

Context& contextOf(lua_State* L) { return *static_cast<Context*>(Vm::owner(L)); }

// Erros da engine viram erros do script, com arquivo e linha. Os do próprio Luau
// são de outro tipo e passam direto.
template <int (*F)(lua_State*, Context&)>
int guarded(lua_State* L) {
    try {
        return F(L, contextOf(L));
    } catch (const std::runtime_error& error) {
        luaL_where(L, 1);
        lua_pushstring(L, error.what());
    } catch (const std::logic_error& error) {
        luaL_where(L, 1);
        lua_pushstring(L, error.what());
    }
    lua_concat(L, 2);
    lua_error(L);
}

// ---- entidades

Entity entityAt(lua_State* L, const Context& c, int index) {
    const auto entity = toEntity(L, index);
    if (!entity) fail("esperada uma entidade, mas veio {}", luaL_typename(L, index));
    if (!c.world.alive(*entity)) fail("a entidade não existe mais");
    return *entity;
}

void requireNetworked(const Context& c, Entity entity) {
    if (!c.world.has<Networked>(entity))
        fail("a entidade não tem \"networked\": true na cena, e os jogadores não veriam a mudança");
}

template <class T>
T& part(const Context& c, Entity entity, const char* name) {
    if (T* value = c.world.find<T>(entity)) return *value;
    fail("a entidade não tem {}", name);
}
Transform& transformOf(const Context& c, Entity entity) { return part<Transform>(c, entity, "Transform"); }
Controls& controlsOf(const Context& c, Entity entity) {
    if (Controls* controls = c.world.find<Controls>(entity)) return *controls;
    fail("a entidade não é um jogador");
}

std::byte* dataOf(const Context& c, ComponentRef ref) {
    const ComponentType& type = c.registry.types()[ref.type];
    if (void* data = type.data(c.world, ref.entity)) return static_cast<std::byte*>(data);
    fail("a entidade não tem mais {}", type.name);
}
const fields::Field& fieldOf(const Context& c, ComponentRef ref, int atom, const char* key) {
    if (const fields::Field* field = c.names.field(ref.type, atom)) return *field;
    fail("{} não tem o campo \"{}\"", c.registry.types()[ref.type].name, key);
}

const char* keyAt(lua_State* L, int& atom) {
    const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostringatom(L, 2, &atom) : nullptr;
    if (!key) fail("nome de campo inválido");
    return key;
}

// Onde o mouse está no plano do jogo: o da pessoa em 2D, ou o chão à altura dela. Vazio se ele não o alcança.
std::optional<Vec3> cursorOf(const Context& c, Entity entity) {
    const Controls& controls = controlsOf(c, entity);
    const Vec3 at = transformOf(c, entity).position;
    const Character* character = c.world.find<Character>(entity);
    const Vec3 normal = character && character->flat ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const float speed = dot(controls.pointer, normal);
    const float away = dot(at - controls.eye, normal);
    if (std::abs(speed) < 1e-4f || away / speed < 0) return std::nullopt;
    return controls.eye + controls.pointer * (away / speed);
}

int getMember(lua_State* L, Context& c, Entity entity, Member member, const char* key) {
    switch (member) {
    case Member::Position: pushVector(L, transformOf(c, entity).position); return 1;
    case Member::Rotation: pushVector(L, toEuler(transformOf(c, entity).rotation)); return 1;
    case Member::Scale: pushVector(L, transformOf(c, entity).scale); return 1;
    case Member::Forward: pushVector(L, rotate(transformOf(c, entity).rotation, {0, 0, -1})); return 1;
    case Member::Name: {
        const Name* name = c.world.find<Name>(entity);
        lua_pushstring(L, name ? name->value.text().c_str() : "");
        return 1;
    }
    case Member::Velocity: {
        const Motion* motion = c.world.find<Motion>(entity);
        pushVector(L, motion ? motion->velocity : c.physics.velocity(entity));
        return 1;
    }
    case Member::Grounded: lua_pushboolean(L, part<Motion>(c, entity, "Character").grounded); return 1;
    case Member::Look: pushVector(L, controlsOf(c, entity).look); return 1;
    case Member::Move: pushVector(L, controlsOf(c, entity).move); return 1;
    case Member::Eye: pushVector(L, controlsOf(c, entity).eye); return 1;
    case Member::Pointer: pushVector(L, controlsOf(c, entity).pointer); return 1;
    case Member::Loading: lua_pushboolean(L, controlsOf(c, entity).loading); return 1;
    case Member::Cursor:
        if (const auto cursor = cursorOf(c, entity)) pushVector(L, *cursor);
        else lua_pushnil(L);
        return 1;
    case Member::IsPlayer: lua_pushboolean(L, c.world.has<Controls>(entity)); return 1;
    case Member::Walking: lua_pushboolean(L, c.walkers && c.walkers->walking(entity)); return 1;
    case Member::Vehicle: {
        const Seated* seated = c.world.find<Seated>(entity);
        pushEntity(L, !seated ? Entity{} : c.world.alive(seated->carrier) ? seated->carrier : seated->seat);
        return 1;
    }
    case Member::Driver: pushEntity(L, c.seats ? c.seats->driver(entity) : Entity{}); return 1;
    case Member::JointPosition: {
        const auto position = c.physics.jointPosition(entity);
        if (position) lua_pushnumber(L, static_cast<double>(*position));
        else lua_pushnil(L);
        return 1;
    }
    case Member::Parent: {
        const Parent* parent = c.world.find<Parent>(entity);
        pushEntity(L, parent && c.world.alive(parent->entity) ? parent->entity : Entity{});
        return 1;
    }
    case Member::Alive: lua_pushboolean(L, true); return 1;
    case Member::None: fail("entidades não têm \"{}\"", key);
    default: fail("\"{0}\" é uma função: use entidade:{0}(...)", key);
    }
}

int index(lua_State* L, Context& c) {
    int atom = -1;
    const char* key = keyAt(L, atom);
    if (const auto ref = toComponent(L, 1)) {
        const std::byte* data = dataOf(c, *ref);
        pushField(L, fieldOf(c, *ref, atom, key), data);
        return 1;
    }
    const Member member = c.names.member(atom);
    if (member == Member::Alive) {
        const auto entity = toEntity(L, 1);
        lua_pushboolean(L, entity && c.world.alive(*entity));
        return 1;
    }
    const Entity entity = entityAt(L, c, 1);
    const int type = c.names.component(atom);
    if (type < 0) return getMember(L, c, entity, member, key);
    if (c.registry.types()[static_cast<size_t>(type)].has(c.world, entity))
        pushComponent(L, {entity, static_cast<size_t>(type)});
    else lua_pushnil(L);
    return 1;
}

void setComponent(lua_State* L, Context& c, Entity entity, const ComponentType& type) {
    if (type.name == "Script") c.replaced.push_back(entity);
    if (lua_isnil(L, 3)) {
        if (c.world.has<Controls>(entity) && (type.name == "Transform" || type.name == "Character"))
            fail("um jogador não fica sem {}", type.name);
        type.remove(c.world, entity);
        return;
    }
    if (!lua_istable(L, 3)) fail("{} recebe uma tabela de campos, ou nil para remover", type.name);
    type.loadJson(c.world, entity, toJson(L, 3));
}

int newindex(lua_State* L, Context& c) {
    int atom = -1;
    const char* key = keyAt(L, atom);
    if (const auto ref = toComponent(L, 1)) {
        std::byte* data = dataOf(c, *ref);
        requireNetworked(c, ref->entity);
        readField(L, 3, fieldOf(c, *ref, atom, key), data);
        return 0;
    }
    const Entity entity = entityAt(L, c, 1);
    requireNetworked(c, entity);
    if (const int type = c.names.component(atom); type >= 0) {
        setComponent(L, c, entity, c.registry.types()[static_cast<size_t>(type)]);
        return 0;
    }
    switch (c.names.member(atom)) {
    case Member::Position: transformOf(c, entity).position = toVector(L, 3); return 0;
    case Member::Rotation: transformOf(c, entity).rotation = fromEuler(toVector(L, 3)); return 0;
    case Member::Scale: transformOf(c, entity).scale = toVector(L, 3); return 0;
    case Member::Name: c.world.add<Name>(entity, {toText(L, 3)}); return 0;
    case Member::Velocity: {
        const Vec3 velocity = toVector(L, 3);
        if (Motion* motion = c.world.find<Motion>(entity)) {
            motion->velocity = velocity;
            motion->grounded = motion->grounded && velocity.y <= 0;
            if (!motion->grounded) motion->ride = {};
        }
        else c.physics.setVelocity(entity, velocity);
        return 0;
    }
    case Member::None: fail("entidades não têm \"{}\"", key);
    default: fail("\"{}\" não pode ser alterado", key);
    }
}

Walkers& walkersOf(const Context& c) {
    if (!c.walkers) fail("não há caminhos aqui");
    return *c.walkers;
}

// Um campo opcional de uma tabela de opções; before se ela não o tiver.
float option(lua_State* L, int table, const char* name, float before) {
    if (lua_isnoneornil(L, table)) return before;
    luaL_checktype(L, table, LUA_TTABLE);
    lua_rawgetfield(L, table, name);
    const float value = lua_isnil(L, -1) ? before : toFloat(L, -1);
    lua_pop(L, 1);
    return value;
}

// npc:walkTo(lugar ou entidade, {speed = 3, distance = 2})
void walkTo(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (c.world.has<Controls>(entity)) fail("quem move um jogador é a pessoa");
    if (c.world.has<Parent>(entity)) fail("uma entidade dentro de outra não anda sozinha");
    part<Character>(c, entity, "Character");
    Walkers::Order order;
    if (toEntity(L, 2)) order.target = entityAt(L, c, 2);
    else order.point = toVector(L, 2);
    if (order.target == entity) fail("uma entidade não vai até ela mesma");
    order.speed = std::max(option(L, 3, "speed", 0), 0.0f);
    order.distance = std::max(option(L, 3, "distance", 0), 0.0f);
    walkersOf(c).walkTo(entity, order);
}

Seats& seatsOf(const Context& c) {
    if (!c.seats) fail("não há assentos aqui");
    return *c.seats;
}

// person:sit(carro ou assento); devolve false se não houver lugar livre.
bool sit(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (c.world.has<Parent>(entity)) fail("uma entidade dentro de outra não se senta");
    const bool done = seatsOf(c).sit(entity, entityAt(L, c, 2));
    if (done && c.walkers) c.walkers->stop(entity);
    return done;
}

// car:drive(gas, steer, handbrake); sem nada, estaciona.
void drive(lua_State* L, const Context& c, Entity entity) {
    part<Vehicle>(c, entity, "Vehicle");
    if (lua_isnoneornil(L, 2)) return c.physics.drive(entity, {});
    const float steer = lua_isnoneornil(L, 3) ? 0 : toFloat(L, 3);
    c.physics.drive(entity, {toFloat(L, 2), steer, lua_toboolean(L, 4) != 0, false});
}

// entity:join(outra, {type = "rope", max = 5}); nil no lugar da outra prende à cena.
void join(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    const Entity other = lua_isnoneornil(L, 2) ? Entity{} : entityAt(L, c, 2);
    if (other == entity) fail("uma entidade não se liga a ela mesma");
    const ComponentType& type = *c.registry.find("Joint");
    Json fields = Json::object();
    if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);
        fields = toJson(L, 3);
        if (!fields.isObject()) fail("as opções da junta são uma tabela de campos");
    }
    const std::optional<Joint> before = c.world.has<Joint>(entity) ? std::optional(c.world.get<Joint>(entity)) : std::nullopt;
    type.remove(c.world, entity); // o que não for dito volta ao padrão
    try {
        type.loadJson(c.world, entity, fields);
    } catch (...) {
        type.remove(c.world, entity);
        if (before) c.world.add<Joint>(entity, *before);
        throw;
    }
    c.world.get<Joint>(entity).with = other;
}

const Rig& rigOf(const Context& c, const Model& model) {
    const Rig* rig = c.rigs ? c.rigs(model.asset) : nullptr;
    if (!rig) fail("\"{}\" não tem partes", model.asset.text());
    return *rig;
}

template <class T>
int pushNames(lua_State* L, const std::vector<T>& named) {
    lua_createtable(L, static_cast<int>(named.size()), 0);
    for (size_t i = 0; i < named.size(); ++i) {
        const std::string& name = named[i].name.text();
        lua_pushlstring(L, name.data(), name.size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// entity:parts(): os nomes das partes do modelo, cada uma antes das que dependem dela.
int parts(lua_State* L, const Context& c, Entity entity) { return pushNames(L, rigOf(c, part<Model>(c, entity, "Model")).nodes); }

// entity:shapes(): os nomes das formas do modelo (morph targets).
int shapes(lua_State* L, const Context& c, Entity entity) { return pushNames(L, rigOf(c, part<Model>(c, entity, "Model")).shapes); }

// Números de um buffer ou texto, em f32, ou de uma lista. what: como a pose.
std::vector<float> toNumbers(lua_State* L, int index, const char* what) {
    std::vector<float> numbers;
    if (const auto bytes = toBytes(L, index)) {
        if (bytes->size() % sizeof(float) != 0) fail("{} são números f32, de 4 bytes, mas o último veio cortado", what);
        ByteReader in(std::as_bytes(std::span(*bytes)));
        numbers.resize(bytes->size() / sizeof(float));
        for (float& number : numbers) number = in.f32();
        if (in.failed()) fail("{} tem um número inválido", what);
        return numbers;
    }
    luaL_checktype(L, index, LUA_TTABLE);
    numbers.resize(static_cast<size_t>(lua_objlen(L, index)));
    for (size_t i = 0; i < numbers.size(); ++i) {
        lua_rawgeti(L, index, static_cast<int>(i + 1));
        numbers[i] = toFloat(L, -1);
        lua_pop(L, 1);
    }
    return numbers;
}

bool isList(lua_State* L, int index) { return !lua_istable(L, index) || lua_objlen(L, index) > 0; } // ou tem nomes

// Uma opção ligada, na tabela que vem depois dos dados.
bool optionAt(lua_State* L, int index, const char* name) {
    if (lua_isnoneornil(L, index)) return false;
    luaL_checktype(L, index, LUA_TTABLE);
    lua_rawgetfield(L, index, name);
    const bool on = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return on;
}

// entity:pose(dados, {relative = true, cut = true}): a pose inteira pronta, no lugar de Animation e Gait; entity:pose() volta a eles.
// dados: buffer ou texto de números f32, ou uma lista de números: por parte, na ordem de entity:parts(), o giro (x y z w) e o lugar
// (x y z), ou só o giro, ou os dois e o tamanho (x y z). Em relação ao modelo; com relative, à parte de cima. cut: troca de uma vez, sem
// passar pelas poses do meio.
void pose(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (lua_isnoneornil(L, 2)) return c.world.remove<ScriptPose>(entity);
    const Rig& rig = rigOf(c, part<Model>(c, entity, "Model"));
    const bool relative = optionAt(L, 3, "relative"), cut = optionAt(L, 3, "cut");
    Blob parts(packPose(toNumbers(L, 2, "a pose"), rig.nodes.size()));
    ScriptPose* worn = c.world.find<ScriptPose>(entity);
    if (!worn) worn = &c.world.add<ScriptPose>(entity);
    if (cut || worn->relative != relative) ++worn->cut;
    worn->parts = std::move(parts);
    worn->relative = relative;
}

// entity:shape({0.3, 0, 1}, {cut = true}), entity:shape({Smile = 0.3}) ou entity:shape(): o peso de cada forma do modelo, na ordem de
// entity:shapes() ou pelo nome; as que faltam ficam em zero. Sem nada, voltam os do arquivo. Aceita também um buffer de f32.
void shape(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (lua_isnoneornil(L, 2)) return c.world.remove<ScriptShapes>(entity);
    const Model& model = part<Model>(c, entity, "Model");
    const Rig& rig = rigOf(c, model);
    if (rig.shapes.empty()) fail("\"{}\" não tem formas", model.asset.text());
    std::vector<float> weights;
    if (isList(L, 2)) {
        weights = toNumbers(L, 2, "a lista de formas");
    } else {
        weights.resize(rig.shapes.size());
        lua_pushnil(L);
        while (lua_next(L, 2)) {
            if (lua_type(L, -2) != LUA_TSTRING) fail("cada peso é de uma forma, pelo nome, ou vem em uma lista");
            const StringId name = toText(L, -2);
            const int found = rig.findShape(name);
            if (found < 0) fail("\"{}\" não tem a forma \"{}\"", model.asset.text(), name.text());
            weights[static_cast<size_t>(found)] = toFloat(L, -1);
            lua_pop(L, 1);
        }
    }
    const bool cut = optionAt(L, 3, "cut");
    Blob data(packShapes(weights, rig.shapes.size()));
    ScriptShapes* worn = c.world.find<ScriptShapes>(entity);
    if (!worn) worn = &c.world.add<ScriptShapes>(entity);
    if (cut) ++worn->cut;
    worn->weights = std::move(data);
}

// 0xRRGGBB ou "#RRGGBB".
uint32_t toTint(lua_State* L, int index) {
    if (lua_type(L, index) == LUA_TNUMBER) {
        const double value = lua_tonumber(L, index);
        if (!(value >= 0 && value <= kNoTint) || value != std::floor(value)) fail("uma cor vai de 0x000000 a 0xFFFFFF");
        return static_cast<uint32_t>(value);
    }
    Color8 color;
    fields::fromJson(toJson(L, index), color);
    return uint32_t{color.r} << 16 | uint32_t{color.g} << 8 | color.b;
}

// entity:tint({Head = "#804020"}), entity:tint(dados) ou entity:tint(): uma cor para cada parte, que multiplica a dela e continua recebendo
// luz. dados: 0xRRGGBB por parte, na ordem de entity:parts(), em uma lista ou em um buffer de u32. O que não for dito volta à cor do modelo.
void tint(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (lua_isnoneornil(L, 2)) return c.world.remove<ScriptTints>(entity);
    const Model& model = part<Model>(c, entity, "Model");
    const Rig& rig = rigOf(c, model);
    std::vector<uint32_t> colors(rig.nodes.size(), kNoTint);
    const auto requireAll = [&](size_t count) {
        if (count != colors.size()) fail("são {} cores, e o modelo tem {} partes", count, colors.size());
    };
    if (const auto bytes = toBytes(L, 2)) {
        if (bytes->size() % sizeof(uint32_t) != 0) fail("as cores são números u32, de 4 bytes, mas a última veio cortada");
        requireAll(bytes->size() / sizeof(uint32_t));
        ByteReader in(std::as_bytes(std::span(*bytes)));
        for (uint32_t& color : colors)
            if ((color = in.u32()) > kNoTint) fail("uma cor vai de 0x000000 a 0xFFFFFF");
    } else if (luaL_checktype(L, 2, LUA_TTABLE); isList(L, 2)) {
        requireAll(static_cast<size_t>(lua_objlen(L, 2)));
        for (size_t i = 0; i < colors.size(); ++i) {
            lua_rawgeti(L, 2, static_cast<int>(i + 1));
            colors[i] = toTint(L, -1);
            lua_pop(L, 1);
        }
    } else {
        lua_pushnil(L);
        while (lua_next(L, 2)) {
            if (lua_type(L, -2) != LUA_TSTRING) fail("cada cor é de uma parte, pelo nome, ou vem em uma lista");
            const StringId name = toText(L, -2);
            const int found = rig.findNode(name);
            if (found < 0) fail("\"{}\" não tem a parte \"{}\"", model.asset.text(), name.text());
            colors[static_cast<size_t>(found)] = toTint(L, -1);
            lua_pop(L, 1);
        }
    }
    std::vector<std::byte> data = packTints(colors);
    if (data.empty()) return c.world.remove<ScriptTints>(entity);
    ScriptTints* worn = c.world.find<ScriptTints>(entity);
    if (!worn) worn = &c.world.add<ScriptTints>(entity);
    worn->colors = Blob(std::move(data));
}

// entity:partAt("HandR", "Throw", 0.4): onde uma parte do modelo fica, na cena, neste momento de uma animação; sem animação, na pose
// dada por entity:pose(), ou em repouso.
// Devolve o lugar e o giro, em graus.
int partAt(lua_State* L, const Context& c, Entity entity) {
    const Model& model = part<Model>(c, entity, "Model");
    const Rig& rig = rigOf(c, model);
    const StringId name = toText(L, 2);
    const int node = rig.findNode(name);
    if (node < 0) fail("\"{}\" não tem a parte \"{}\"", model.asset.text(), name.text());
    const ScriptPose* worn = c.world.find<ScriptPose>(entity);
    std::vector<Mat3x4> nodes(rig.nodes.size());
    Pose pose;
    if (!lua_isnoneornil(L, 3)) {
        const StringId wanted = toText(L, 3);
        const int clip = rig.findClip(wanted);
        if (clip < 0) fail("\"{}\" não tem a animação \"{}\"", model.asset.text(), wanted.text());
        sampleClip(rig, rig.clips[static_cast<size_t>(clip)], lua_isnoneornil(L, 4) ? 0 : toFloat(L, 4), pose);
        placeNodes(rig, pose, nodes);
    } else if (!worn || !placePose(rig, worn->parts.bytes(), worn->relative, nodes)) {
        restPose(rig, pose);
        placeNodes(rig, pose, nodes);
    }
    Transform local;
    decompose(nodes[static_cast<size_t>(node)], local.position, local.rotation, local.scale);
    const Transform at = combine(modelTransform(worldTransform(c.world, entity), model), local);
    pushVector(L, at.position);
    pushVector(L, toEuler(at.rotation));
    return 2;
}

// entity:showTo(ana), entity:showTo({ana, caio}) ou entity:showTo(): só estas pessoas a veem e esbarram nela; sem nada, todas. Em quem tem
// um Part, vale para a parte do mundo.
void showTo(lua_State* L, const Context& c, Entity entity) {
    requireNetworked(c, entity);
    if (lua_isnoneornil(L, 2)) return c.world.remove<Audience>(entity);
    Audience audience;
    const auto add = [&](int index) {
        const Entity person = entityAt(L, c, index);
        controlsOf(c, person); // só jogadores
        audience.people.push_back(person);
    };
    if (lua_istable(L, 2)) {
        const int count = lua_objlen(L, 2);
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, 2, i);
            add(-1);
            lua_pop(L, 1);
        }
    } else {
        add(2);
    }
    const ComponentType* part = c.registry.find("Part");
    audience.part = part && part->has(c.world, entity);
    c.world.add<Audience>(entity, std::move(audience));
}

bool controlBit(lua_State* L, const Context& c, uint32_t mask) {
    const std::string_view action = luaL_checkstring(L, 2);
    const auto found = std::ranges::find(c.actions, action);
    if (found == c.actions.end()) fail("a ação \"{}\" não está em input.json", action);
    return (mask >> (found - c.actions.begin()) & 1) != 0;
}

int namecall(lua_State* L, Context& c) {
    int atom = -1;
    const char* method = lua_namecallatom(L, &atom);
    if (!method) fail("chamada inválida");
    const Entity entity = entityAt(L, c, 1);
    switch (c.names.member(atom)) {
    case Member::Destroy:
        if (c.world.has<Controls>(entity)) fail("um jogador só sai quando se desconecta");
        requireNetworked(c, entity);
        destroyTree(c.world, entity);
        return 0;
    case Member::Shatter: { // crate:shatter(lugar da batida, força)
        requireNetworked(c, entity);
        if (c.world.has<Controls>(entity)) fail("um jogador não se quebra; para o corpo cair, use Ragdoll");
        part<Model>(c, entity, "Model");
        ScriptBreak order{.entity = entity};
        if (!lua_isnoneornil(L, 2)) order.point = toVector(L, 2);
        if (!lua_isnoneornil(L, 3)) order.force = std::max(toFloat(L, 3), 0.0f);
        c.breaks.push_back(order);
        return 0;
    }
    case Member::Push: c.physics.addImpulse(entity, toVector(L, 2)); return 0;
    case Member::Rotate: {
        requireNetworked(c, entity);
        Transform& transform = transformOf(c, entity);
        transform.rotation = normalize(fromEuler(toVector(L, 2)) * transform.rotation);
        return 0;
    }
    case Member::Teleport: { // door:teleport(lugar, giro)
        requireNetworked(c, entity);
        Transform& transform = transformOf(c, entity);
        transform.position = toVector(L, 2);
        if (!lua_isnoneornil(L, 3)) transform.rotation = fromEuler(toVector(L, 3));
        if (Leap* leap = c.world.find<Leap>(entity)) ++leap->count;
        else c.world.add<Leap>(entity, {1});
        return 0;
    }
    case Member::LookAt: {
        requireNetworked(c, entity);
        Transform& transform = transformOf(c, entity);
        const Vec3 path = toVector(L, 2) - transform.position;
        if (length(path) < 1e-4f) return 0;
        const float degrees = 1 / radians(1);
        transform.rotation = fromEuler({std::atan2(path.y, std::hypot(path.x, path.z)) * degrees,
                                        std::atan2(-path.x, -path.z) * degrees, 0});
        return 0;
    }
    case Member::Play: {
        requireNetworked(c, entity);
        Animation* animation = c.world.find<Animation>(entity);
        if (!animation) animation = &c.world.add<Animation>(entity);
        animation->action = toText(L, 2);
        animation->part = lua_isnoneornil(L, 3) ? StringId() : toText(L, 3);
        ++animation->times;
        return 0;
    }
    case Member::PlayFrames: {
        requireNetworked(c, entity);
        Sprite& sprite = part<Sprite>(c, entity, "Sprite");
        const int first = luaL_checkinteger(L, 2), count = luaL_optinteger(L, 3, 1);
        if (first < 1 || count < 1) fail("os quadros são contados a partir de 1");
        if (SpriteGait* gait = c.world.find<SpriteGait>(entity)) { // e depois volta a andar
            gait->action = static_cast<uint32_t>(first);
            gait->actionFrames = static_cast<uint32_t>(count);
            ++gait->times;
            return 0;
        }
        sprite.frame = static_cast<uint32_t>(first);
        sprite.frames = static_cast<uint32_t>(count);
        sprite.loop = false;
        ++sprite.times;
        return 0;
    }
    case Member::Burst: {
        requireNetworked(c, entity);
        Particles* particles = c.world.find<Particles>(entity);
        if (!particles) fail("a entidade não tem Particles");
        ++particles->times;
        return 0;
    }
    case Member::Child: {
        const StringId name = toText(L, 2);
        Entity found;
        c.world.each<const Name>([&](Entity candidate, const Name& own) {
            if (own.value != name || candidate.index >= found.index) return;
            for (const Parent* above = c.world.find<Parent>(candidate); above; above = c.world.find<Parent>(above->entity))
                if (above->entity == entity) return void(found = candidate);
        });
        pushEntity(L, found);
        return 1;
    }
    case Member::Attach: {
        requireNetworked(c, entity);
        const Entity owner = entityAt(L, c, 2);
        requireNetworked(c, owner);
        if (owner == entity) fail("uma entidade não se prende a ela mesma");
        c.world.add<Attachment>(entity, {lua_isnoneornil(L, 3) ? StringId() : toText(L, 3), 0, owner});
        return 0;
    }
    case Member::ShowTo: showTo(L, c, entity); return 0;
    case Member::WalkTo: walkTo(L, c, entity); return 0;
    case Member::Stop: walkersOf(c).stop(entity); return 0;
    case Member::Sit: lua_pushboolean(L, sit(L, c, entity)); return 1;
    case Member::StandUp: seatsOf(c).standUp(entity); return 0;
    case Member::Drive: drive(L, c, entity); return 0;
    case Member::Join: join(L, c, entity); return 0;
    case Member::Parts: return parts(L, c, entity);
    case Member::PartAt: return partAt(L, c, entity);
    case Member::Pose: pose(L, c, entity); return 0;
    case Member::Shapes: return shapes(L, c, entity);
    case Member::Shape: shape(L, c, entity); return 0;
    case Member::Tint: tint(L, c, entity); return 0;
    case Member::Send: c.send(entity, luaL_checkstring(L, 2), L, 3); return 0;
    case Member::Down: lua_pushboolean(L, controlBit(L, c, controlsOf(c, entity).down)); return 1;
    case Member::Pressed: lua_pushboolean(L, controlBit(L, c, controlsOf(c, entity).pressed)); return 1;
    default: fail("entidades não têm a função \"{}\"", method);
    }
}

int describe(lua_State* L, Context& c) {
    std::string text;
    if (const auto ref = toComponent(L, 1)) {
        text = c.registry.types()[ref->type].name;
    } else if (const auto entity = toEntity(L, 1)) {
        const Name* name = c.world.find<Name>(*entity);
        text = std::format("Entidade {}{}", entity->index, name ? " \"" + name->value.text() + "\"" : "");
        if (!c.world.alive(*entity)) text += " (destruída)";
    }
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

// ---- world

// world.create({Transform = {...}}) ou world.create("door.json", {Transform = {...}})
int create(lua_State* L, Context& c) {
    const bool copy = lua_type(L, 1) == LUA_TSTRING;
    const int table = copy ? 2 : 1;
    Json source = Json::object();
    if (!copy || !lua_isnoneornil(L, table)) {
        luaL_checktype(L, table, LUA_TTABLE);
        Json components = toJson(L, table);
        if (!components.isObject()) fail("world.create recebe uma tabela de componentes");
        source.set("components", std::move(components));
    }
    if (copy) {
        if (!c.objects) fail("não há objetos reutilizáveis aqui");
        source.set("object", lua_tostring(L, 1));
        source = c.objects->expand(source);
    }
    const Entity root = loadTree(c.registry, source, c.world);
    for (const Entity entity : treeOf(c.world, root)) // os jogadores só têm o que vem pela rede
        if (!c.world.has<Networked>(entity)) c.world.add<Networked>(entity);
    pushEntity(L, root);
    return 1;
}

int loadScene(lua_State* L, Context& c) {
    const std::string name = luaL_checkstring(L, 1);
    if (!c.scenes.contains(name)) fail("não existe a cena \"{}\" em scenes/", name);
    c.sceneRequest = name;
    return 0;
}

int scene(lua_State* L, Context& c) {
    lua_pushlstring(L, c.scene.data(), c.scene.size());
    return 1;
}

int online(lua_State* L, Context& c) { // outras pessoas podem entrar nesta partida
    lua_pushboolean(L, c.online);
    return 1;
}

int find(lua_State* L, Context& c) {
    const StringId name(luaL_checkstring(L, 1));
    Entity found;
    c.world.each<const Name>([&](Entity entity, const Name& candidate) {
        if (candidate.value == name && entity.index < found.index) found = entity;
    });
    pushEntity(L, found);
    return 1;
}

int pushList(lua_State* L, std::vector<Entity> entities) {
    std::ranges::sort(entities, {}, &Entity::index);
    lua_createtable(L, static_cast<int>(entities.size()), 0);
    for (size_t i = 0; i < entities.size(); ++i) {
        pushEntity(L, entities[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int findAll(lua_State* L, Context& c) {
    const StringId name(luaL_checkstring(L, 1));
    std::vector<Entity> found;
    c.world.each<const Name>([&](Entity entity, const Name& candidate) {
        if (candidate.value == name) found.push_back(entity);
    });
    return pushList(L, std::move(found));
}

int with(lua_State* L, Context& c) {
    const std::string_view name = luaL_checkstring(L, 1);
    const ComponentType* type = c.registry.find(name);
    if (!type) fail("componente desconhecido \"{}\"", name);
    std::vector<Entity> found;
    c.world.eachEntity([&](Entity entity) {
        if (type->has(c.world, entity)) found.push_back(entity);
    });
    return pushList(L, std::move(found));
}

int players(lua_State* L, Context& c) {
    std::vector<Entity> found;
    c.world.each<const Controls>([&](Entity entity, const Controls&) { found.push_back(entity); });
    return pushList(L, std::move(found));
}

int raycast(lua_State* L, Context& c) {
    const Entity ignored = lua_isnoneornil(L, 3) ? Entity{} : entityAt(L, c, 3);
    const auto hit = c.physics.raycast(toVector(L, 1), toVector(L, 2), ignored);
    if (!hit) return 0;
    lua_createtable(L, 0, 4);
    pushEntity(L, hit->entity);
    lua_rawsetfield(L, -2, "entity");
    pushVector(L, hit->position);
    lua_rawsetfield(L, -2, "position");
    pushVector(L, hit->normal);
    lua_rawsetfield(L, -2, "normal");
    lua_pushnumber(L, hit->distance);
    lua_rawsetfield(L, -2, "distance");
    return 1;
}

// O chão do terreno acima ou abaixo de um ponto; nil se não houver.
int terrainAt(lua_State* L, Context& c) {
    const auto spot = eng::terrainAt(c.world, c.terrains, toVector(L, 1));
    if (!spot) return 0;
    lua_createtable(L, 0, 4);
    pushEntity(L, spot->entity);
    lua_rawsetfield(L, -2, "entity");
    lua_pushnumber(L, spot->height);
    lua_rawsetfield(L, -2, "height");
    pushVector(L, spot->normal);
    lua_rawsetfield(L, -2, "normal");
    lua_pushinteger(L, static_cast<int>(spot->ground));
    lua_rawsetfield(L, -2, "ground");
    return 1;
}

// O bloco que há em um ponto; nil se não houver.
int tileAt(lua_State* L, Context& c) {
    const auto spot = eng::tileAt(c.world, c.tiles, toVector(L, 1));
    if (!spot) return 0;
    lua_createtable(L, 0, 5);
    pushEntity(L, spot->entity);
    lua_rawsetfield(L, -2, "entity");
    lua_pushinteger(L, spot->tile);
    lua_rawsetfield(L, -2, "tile");
    lua_pushstring(L, nameOf(spot->kind));
    lua_rawsetfield(L, -2, "kind");
    lua_pushinteger(L, spot->x);
    lua_rawsetfield(L, -2, "x");
    lua_pushinteger(L, spot->y);
    lua_rawsetfield(L, -2, "y");
    return 1;
}

// Os pontos por onde passar, sem o de partida; nil se não houver caminho.
int findPath(lua_State* L, Context& c) {
    Character character;
    character.radius = option(L, 3, "radius", character.radius);
    character.height = option(L, 3, "height", character.height);
    const Path path = walkersOf(c).findPath(toVector(L, 1), toVector(L, 2), character);
    if (!path.complete) return 0;
    lua_createtable(L, static_cast<int>(path.points.size()), 0);
    for (size_t i = 0; i < path.points.size(); ++i) {
        pushVector(L, path.points[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

std::optional<uint32_t> personAt(lua_State* L, const Context& c, int index) {
    if (lua_isnoneornil(L, index)) return {};
    const Entity player = entityAt(L, c, index);
    controlsOf(c, player); // só jogadores
    return player.index;
}

int playSound(lua_State* L, Context& c) {
    constexpr size_t kMaxSounds = 64; // por passo
    const ScriptSound sound{toText(L, 1), lua_isnoneornil(L, 2) ? std::optional<Vec3>() : toVector(L, 2),
                            lua_isnoneornil(L, 3) ? 1.0f : toFloat(L, 3), personAt(L, c, 4)};
    if (c.sounds.size() < kMaxSounds) c.sounds.push_back(sound);
    return 0;
}

int time(lua_State* L, Context&) {
    lua_pushnumber(L, Vm::of(L).time());
    return 1;
}

// ---- ui

GuiStore& guiOf(const Context& c) {
    if (!c.gui) fail("não há interface aqui");
    return *c.gui;
}

int setValue(lua_State* L, Context& c) {
    const char* name = luaL_checkstring(L, 1);
    luaL_checkany(L, 2);
    constexpr size_t kMaxScreenText = 16 * 1024; // as telas conferem o tamanho do valor inteiro
    if (lua_type(L, 2) == LUA_TBUFFER) { // dados de uma peça, como as figuras de "quads"
        const std::string_view data = *toBytes(L, 2);
        guiOf(c).setData(name, std::as_bytes(std::span(data)), personAt(L, c, 3));
        return 0;
    }
    guiOf(c).set(name, lua_isnil(L, 2) ? Json() : toJson(L, 2, 0, kMaxScreenText), personAt(L, c, 3));
    return 0;
}

template <bool Shown>
int showScreen(lua_State* L, Context& c) {
    guiOf(c).show(luaL_checkstring(L, 1), Shown, personAt(L, c, 2));
    return 0;
}

int isOpen(lua_State* L, Context& c) {
    lua_pushboolean(L, guiOf(c).shown(luaL_checkstring(L, 1), personAt(L, c, 2)));
    return 1;
}

// ---- assets

std::filesystem::path assetAt(lua_State* L, const Context& c) {
    if (c.assets.empty()) fail("não há arquivos do jogo aqui");
    return resolveInside(c.assets, luaL_checkstring(L, 1));
}

int assetSize(lua_State* L, Context& c) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(assetAt(L, c), error);
    if (error) lua_pushnil(L);
    else lua_pushnumber(L, static_cast<double>(size));
    return 1;
}

// assets.read("data/map.bin", começo, tamanho): um buffer com os bytes do arquivo, ou com os que houver a partir do começo.
int readAsset(lua_State* L, Context& c) {
    constexpr double kMost = 128.0 * 1024 * 1024; // de uma vez; a memória dos scripts também tem limite
    const std::filesystem::path path = assetAt(L, c);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) fail("não foi possível abrir assets/{}", lua_tostring(L, 1));
    const auto size = static_cast<double>(file.tellg());
    const double start = luaL_optnumber(L, 2, 0), wanted = luaL_optnumber(L, 3, size);
    if (!(start >= 0) || !(wanted >= 0)) fail("o começo e o tamanho não podem ser negativos");
    const double count = std::floor(std::min(wanted, std::max(size - std::floor(start), 0.0)));
    if (count > kMost) fail("assets/{}: {} bytes é demais para ler de uma vez; leia em partes", lua_tostring(L, 1), count);
    void* const memory = lua_newbuffer(L, static_cast<size_t>(count));
    file.seekg(static_cast<std::streamoff>(start));
    if (count > 0 && !file.read(static_cast<char*>(memory), static_cast<std::streamsize>(count))) fail("não foi possível ler assets/{}", lua_tostring(L, 1));
    return 1;
}

// ---- save

SaveStore& savesOf(const Context& c) {
    if (!c.saves) fail("não há progresso gravado aqui");
    return *c.saves;
}

int getSaved(lua_State* L, Context& c) {
    const char* name = luaL_checkstring(L, 1);
    const Json* value = savesOf(c).find(name, personAt(L, c, 2));
    if (value) pushSaved(L, *value);
    else lua_pushnil(L);
    return 1;
}

int setSaved(lua_State* L, Context& c) {
    const char* name = luaL_checkstring(L, 1);
    luaL_checkany(L, 2);
    savesOf(c).set(name, lua_isnil(L, 2) ? Json() : toSaved(L, 2), personAt(L, c, 3));
    return 0;
}

int clearSaved(lua_State* L, Context& c) {
    savesOf(c).clear(personAt(L, c, 1));
    return 0;
}

} // namespace

void registerApi(Vm& vm) {
    lua_State* L = vm.main();
    lua_callbacks(L)->useratom = [](lua_State* state, const char* text, size_t size) {
        return contextOf(state).names.find({text, size});
    };

    constexpr luaL_Reg kWorld[]{{"create", guarded<create>},   {"find", guarded<find>},
                                {"findAll", guarded<findAll>}, {"with", guarded<with>},
                                {"players", guarded<players>}, {"raycast", guarded<raycast>}, {"terrainAt", guarded<terrainAt>},
                                {"tileAt", guarded<tileAt>},
                                {"playSound", guarded<playSound>}, {"time", guarded<time>},
                                {"findPath", guarded<findPath>},
                                {"loadScene", guarded<loadScene>}, {"scene", guarded<scene>},
                                {"online", guarded<online>},
                                {nullptr, nullptr}};
    luaL_register(L, "world", kWorld);
    lua_pop(L, 1);

    constexpr luaL_Reg kUi[]{{"set", guarded<setValue>},
                             {"show", guarded<showScreen<true>>},
                             {"hide", guarded<showScreen<false>>},
                             {"isOpen", guarded<isOpen>},
                             {nullptr, nullptr}};
    luaL_register(L, "ui", kUi);
    lua_pop(L, 1);

    constexpr luaL_Reg kAssets[]{{"read", guarded<readAsset>}, {"size", guarded<assetSize>}, {nullptr, nullptr}};
    luaL_register(L, "assets", kAssets);
    lua_pop(L, 1);

    constexpr luaL_Reg kSave[]{{"get", guarded<getSaved>},
                               {"set", guarded<setSaved>},
                               {"clear", guarded<clearSaved>},
                               {nullptr, nullptr}};
    luaL_register(L, "save", kSave);
    lua_pop(L, 1);

    // Todas as entidades e componentes compartilham uma metatable.
    constexpr luaL_Reg kEntity[]{{"__index", guarded<index>},       {"__newindex", guarded<newindex>},
                                 {"__namecall", guarded<namecall>}, {"__tostring", guarded<describe>},
                                 {nullptr, nullptr}};
    pushEntity(L, {0, 0});
    lua_newtable(L);
    luaL_register(L, nullptr, kEntity);
    lua_pushliteral(L, "protegida");
    lua_setfield(L, -2, "__metatable");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
    lua_setlightuserdataname(L, kEntityTag, "Entity");
    lua_setlightuserdataname(L, kComponentTag, "Component");
}

} // namespace eng::script
