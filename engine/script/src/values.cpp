#include "values.h"

#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace eng::script {
namespace {

static_assert(sizeof(void*) == 8, "entidades ocupam um ponteiro de 64 bits");

constexpr double kLargest = 1e9;        // além disso a física perde o sentido
constexpr uint32_t kIndexBits = 24;     // em ComponentRef; o resto é a geração e o tipo
constexpr int kMaxDepth = 16;
constexpr const char* kVectorKey = "$vector"; // em arquivos de progresso

[[noreturn]] void wrongType(lua_State* L, int index, const char* expected) {
    throw std::runtime_error(std::format("esperado {}, mas veio {}", expected, luaL_typename(L, index)));
}

double checkedNumber(double value) {
    if (!(std::abs(value) <= kLargest)) throw std::runtime_error("número infinito, indefinido ou grande demais");
    return value;
}

template <class T>
T& at(std::byte* component, const fields::Field& field) {
    return *reinterpret_cast<T*>(component + field.offset);
}
template <class T>
const T& at(const std::byte* component, const fields::Field& field) {
    return *reinterpret_cast<const T*>(component + field.offset);
}

std::string_view keyText(lua_State* L, int index) {
    if (lua_type(L, index) != LUA_TSTRING) wrongType(L, index, "um nome de campo");
    size_t size = 0;
    const char* text = lua_tolstring(L, index, &size);
    return {text, size};
}

} // namespace

void pushEntity(lua_State* L, Entity entity) {
    if (entity == Entity{}) {
        lua_pushnil(L);
        return;
    }
    const uint64_t bits = uint64_t{entity.generation} << 32 | entity.index;
    lua_pushlightuserdatatagged(L, reinterpret_cast<void*>(bits), kEntityTag);
}

void pushComponent(lua_State* L, ComponentRef component) {
    if (component.entity.index >> kIndexBits) throw std::runtime_error("entidades demais no mundo");
    const uint64_t bits =
        uint64_t{component.entity.generation} << 32 | uint64_t{component.type} << kIndexBits | component.entity.index;
    lua_pushlightuserdatatagged(L, reinterpret_cast<void*>(bits), kComponentTag);
}

void pushVector(lua_State* L, Vec3 value) { lua_pushvector(L, value.x, value.y, value.z); }

void pushJson(lua_State* L, const Json& value) {
    luaL_checkstack(L, 4, "dados aninhados demais");
    switch (value.type()) {
    case Json::Type::Null: lua_pushnil(L); return;
    case Json::Type::Bool: lua_pushboolean(L, value.boolean()); return;
    case Json::Type::Number: lua_pushnumber(L, value.number()); return;
    case Json::Type::String: lua_pushlstring(L, value.string().data(), value.string().size()); return;
    case Json::Type::Array: {
        const auto items = value.items();
        bool numbers = items.size() == 3;
        for (const Json& item : items) numbers &= item.type() == Json::Type::Number;
        if (numbers) {
            pushVector(L, {items[0].real(), items[1].real(), items[2].real()});
            return;
        }
        lua_createtable(L, static_cast<int>(items.size()), 0);
        for (size_t i = 0; i < items.size(); ++i) {
            pushJson(L, items[i]);
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
        break;
    }
    case Json::Type::Object:
        lua_createtable(L, 0, static_cast<int>(value.keys().size()));
        for (size_t i = 0; i < value.keys().size(); ++i) {
            const std::string& key = value.keys()[i];
            lua_pushlstring(L, key.data(), key.size());
            pushJson(L, value.items()[i]);
            lua_rawset(L, -3);
        }
        break;
    }
    lua_setreadonly(L, -1, true);
}

void pushField(lua_State* L, const fields::Field& field, const std::byte* component) {
    using fields::Kind;
    switch (field.kind) {
    case Kind::Bool: lua_pushboolean(L, at<bool>(component, field)); return;
    case Kind::Float: lua_pushnumber(L, at<float>(component, field)); return;
    case Kind::Int: lua_pushinteger(L, at<int32_t>(component, field)); return;
    case Kind::Unsigned: lua_pushunsigned(L, at<uint32_t>(component, field)); return;
    case Kind::Text: {
        const std::string& text = at<StringId>(component, field).text();
        lua_pushlstring(L, text.data(), text.size());
        return;
    }
    case Kind::Vec3: pushVector(L, at<Vec3>(component, field)); return;
    case Kind::Quat: pushVector(L, toEuler(at<Quat>(component, field))); return;
    case Kind::Color: pushJson(L, fields::toJson(at<Color8>(component, field))); return;
    case Kind::Json: pushJson(L, at<Json>(component, field)); return;
    case Kind::Blob: {
        const std::span<const std::byte> bytes = at<Blob>(component, field).bytes();
        lua_pushlstring(L, reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return;
    }
    }
}

std::optional<Entity> toEntity(lua_State* L, int index) {
    if (lua_type(L, index) != LUA_TLIGHTUSERDATA || lua_lightuserdatatag(L, index) != kEntityTag) return std::nullopt;
    const auto bits = reinterpret_cast<uint64_t>(lua_tolightuserdatatagged(L, index, kEntityTag));
    return Entity{static_cast<uint32_t>(bits), static_cast<uint32_t>(bits >> 32)};
}

std::optional<ComponentRef> toComponent(lua_State* L, int index) {
    if (lua_type(L, index) != LUA_TLIGHTUSERDATA || lua_lightuserdatatag(L, index) != kComponentTag)
        return std::nullopt;
    const auto bits = reinterpret_cast<uint64_t>(lua_tolightuserdatatagged(L, index, kComponentTag));
    const auto low = static_cast<uint32_t>(bits);
    return ComponentRef{{low & ((1u << kIndexBits) - 1), static_cast<uint32_t>(bits >> 32)}, low >> kIndexBits};
}

float toFloat(lua_State* L, int index) {
    if (lua_type(L, index) != LUA_TNUMBER) wrongType(L, index, "um número");
    return static_cast<float>(checkedNumber(lua_tonumber(L, index)));
}

Vec3 toVector(lua_State* L, int index) {
    const float* value = lua_tovector(L, index);
    if (!value) wrongType(L, index, "um vector");
    for (int i = 0; i < 3; ++i) checkedNumber(value[i]);
    return {value[0], value[1], value[2]};
}

std::optional<std::string_view> toBytes(lua_State* L, int index) {
    size_t size = 0;
    if (const void* data = lua_tobuffer(L, index, &size)) return std::string_view(static_cast<const char*>(data), size);
    if (lua_type(L, index) != LUA_TSTRING) return std::nullopt;
    const char* text = lua_tolstring(L, index, &size);
    return std::string_view(text, size);
}

static std::string plainText(lua_State* L, int index, size_t most = kMaxText) {
    if (lua_type(L, index) != LUA_TSTRING) wrongType(L, index, "um texto");
    const std::string_view text = keyText(L, index);
    if (text.size() > most) throw std::runtime_error(std::format("texto com mais de {} bytes", most));
    return std::string(text);
}

StringId toText(lua_State* L, int index) { return StringId(plainText(L, index)); }

Json toJson(lua_State* L, int index, int depth, size_t maxText) {
    if (depth > kMaxDepth) throw std::runtime_error("tabela aninhada demais");
    luaL_checkstack(L, 4, "dados aninhados demais");
    index = lua_absindex(L, index);
    switch (lua_type(L, index)) {
    case LUA_TNIL: return {};
    case LUA_TBOOLEAN: return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER: return checkedNumber(lua_tonumber(L, index));
    case LUA_TSTRING: return plainText(L, index, maxText); // sem StringId: textos de tela mudam sem parar
    case LUA_TVECTOR: return fields::toJson(toVector(L, index));
    case LUA_TTABLE: break;
    default: wrongType(L, index, "um número, texto, vector ou tabela");
    }
    if (const int count = lua_objlen(L, index); count > 0) {
        Json list = Json::array();
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, index, i);
            list.push(toJson(L, -1, depth + 1, maxText));
            lua_pop(L, 1);
        }
        return list;
    }
    Json object = Json::object();
    for (int next = lua_rawiter(L, index, 0); next >= 0; next = lua_rawiter(L, index, next)) {
        object.set(std::string(keyText(L, -2)), toJson(L, -1, depth + 1, maxText));
        lua_pop(L, 2);
    }
    return object;
}

Json toSaved(lua_State* L, int index, int depth) {
    if (depth > kMaxDepth) throw std::runtime_error("tabela aninhada demais");
    luaL_checkstack(L, 4, "dados aninhados demais");
    index = lua_absindex(L, index);
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN: return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER: {
        const double value = lua_tonumber(L, index);
        if (!std::isfinite(value)) throw std::runtime_error("número infinito ou indefinido");
        return value;
    }
    case LUA_TSTRING: return std::string(keyText(L, index));
    case LUA_TVECTOR: {
        Json object = Json::object();
        object.set(kVectorKey, fields::toJson(toVector(L, index)));
        return object;
    }
    case LUA_TTABLE: break;
    default: wrongType(L, index, "um número, texto, true, false, vector ou tabela");
    }
    const int count = lua_objlen(L, index);
    Json result = count > 0 ? Json::array() : Json::object();
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, index, i);
        result.push(toSaved(L, -1, depth + 1));
        lua_pop(L, 1);
    }
    int entries = 0;
    for (int next = lua_rawiter(L, index, 0); next >= 0; next = lua_rawiter(L, index, next)) {
        ++entries;
        if (count == 0) {
            if (lua_type(L, -2) != LUA_TSTRING)
                throw std::runtime_error("uma tabela gravada usa textos como chaves, ou é uma lista: 1, 2, 3...");
            result.set(std::string(keyText(L, -2)), toSaved(L, -1, depth + 1));
        }
        lua_pop(L, 2);
    }
    if (count > 0 && entries != count) throw std::runtime_error("uma tabela gravada não mistura lista com chaves de texto");
    return result;
}

void pushSaved(lua_State* L, const Json& value) {
    luaL_checkstack(L, 4, "dados aninhados demais");
    if (value.isArray()) {
        const auto items = value.items();
        lua_createtable(L, static_cast<int>(items.size()), 0);
        for (size_t i = 0; i < items.size(); ++i) {
            pushSaved(L, items[i]);
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    } else if (value.isObject()) {
        const auto& keys = value.keys();
        if (keys.size() == 1 && keys[0] == kVectorKey) {
            Vec3 vector;
            fields::fromJson(value.items()[0], vector);
            pushVector(L, vector);
            return;
        }
        lua_createtable(L, 0, static_cast<int>(keys.size()));
        for (size_t i = 0; i < keys.size(); ++i) {
            lua_pushlstring(L, keys[i].data(), keys[i].size());
            pushSaved(L, value.items()[i]);
            lua_rawset(L, -3);
        }
    } else {
        pushJson(L, value);
    }
}

void readField(lua_State* L, int index, const fields::Field& field, std::byte* component) {
    using fields::Kind;
    switch (field.kind) {
    case Kind::Bool:
        if (!lua_isboolean(L, index)) wrongType(L, index, "true ou false");
        at<bool>(component, field) = lua_toboolean(L, index) != 0;
        return;
    case Kind::Float: at<float>(component, field) = toFloat(L, index); return;
    case Kind::Int: fields::fromJson(toJson(L, index), at<int32_t>(component, field)); return;
    case Kind::Unsigned: fields::fromJson(toJson(L, index), at<uint32_t>(component, field)); return;
    case Kind::Text: at<StringId>(component, field) = toText(L, index); return;
    case Kind::Vec3: at<Vec3>(component, field) = toVector(L, index); return;
    case Kind::Quat: at<Quat>(component, field) = fromEuler(toVector(L, index)); return;
    case Kind::Color: fields::fromJson(toJson(L, index), at<Color8>(component, field)); return;
    case Kind::Json: at<Json>(component, field) = toJson(L, index); return;
    case Kind::Blob: {
        const auto bytes = toBytes(L, index);
        if (!bytes) wrongType(L, index, "um buffer ou um texto");
        at<Blob>(component, field) = Blob(std::as_bytes(std::span(*bytes)));
        return;
    }
    }
}

} // namespace eng::script
