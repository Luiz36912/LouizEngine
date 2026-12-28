#pragma once
#include <engine/core/blob.h>
#include <engine/core/bytes.h>
#include <engine/core/color.h>
#include <engine/core/json.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Visitantes de fields(). Para aceitar um novo tipo de dado, inclua-o em Kind e nas
// funções abaixo. Json só serve a componentes que não vão pela rede.
namespace eng::fields {

enum class Kind : uint8_t { Bool, Float, Int, Unsigned, Text, Vec3, Quat, Color, Json, Blob };

// Onde está um campo dentro do componente, para scripts e editor.
struct Field {
    std::string name;
    Kind kind{};
    size_t offset = 0;
};

Json toJson(bool value);
Json toJson(float value);
Json toJson(int32_t value);
Json toJson(uint32_t value);
Json toJson(StringId value);
Json toJson(Vec3 value);
Json toJson(Quat value);
Json toJson(Color8 value); // "#RRGGBB" ou "#RRGGBBAA"
Json toJson(const Json& value);
Json toJson(const Blob& value); // dois algarismos hexadecimais por byte

void fromJson(const Json& json, bool& value);
void fromJson(const Json& json, float& value);
void fromJson(const Json& json, int32_t& value);
void fromJson(const Json& json, uint32_t& value);
void fromJson(const Json& json, StringId& value);
void fromJson(const Json& json, Vec3& value);
void fromJson(const Json& json, Quat& value); // 4 números, ou 3 ângulos em graus
void fromJson(const Json& json, Color8& value);
void fromJson(const Json& json, Json& value);
void fromJson(const Json& json, Blob& value);

void write(ByteWriter& out, bool value);
void write(ByteWriter& out, float value);
void write(ByteWriter& out, int32_t value);
void write(ByteWriter& out, uint32_t value);
void write(ByteWriter& out, StringId value);
void write(ByteWriter& out, Vec3 value);
void write(ByteWriter& out, Quat value);
void write(ByteWriter& out, Color8 value);
void write(ByteWriter& out, const Blob& value); // até 65535 bytes

void read(ByteReader& in, bool& value);
void read(ByteReader& in, float& value);
void read(ByteReader& in, int32_t& value);
void read(ByteReader& in, uint32_t& value);
void read(ByteReader& in, StringId& value);
void read(ByteReader& in, Vec3& value);
void read(ByteReader& in, Quat& value);
void read(ByteReader& in, Color8& value);
void read(ByteReader& in, Blob& value);

constexpr Kind kindOf(const bool&) { return Kind::Bool; }
constexpr Kind kindOf(const float&) { return Kind::Float; }
constexpr Kind kindOf(const int32_t&) { return Kind::Int; }
constexpr Kind kindOf(const uint32_t&) { return Kind::Unsigned; }
constexpr Kind kindOf(const StringId&) { return Kind::Text; }
constexpr Kind kindOf(const eng::Vec3&) { return Kind::Vec3; }
constexpr Kind kindOf(const eng::Quat&) { return Kind::Quat; }
constexpr Kind kindOf(const Color8&) { return Kind::Color; }
inline Kind kindOf(const eng::Json&) { return Kind::Json; }
inline Kind kindOf(const eng::Blob&) { return Kind::Blob; }

template <class T>
Json save(const T& value) {
    Json json = Json::object();
    auto visitor = [&](const char* name, const auto& field) { json.set(name, toJson(field)); };
    T copy = value;
    copy.fields(visitor);
    return json;
}

// Campos ausentes mantêm o valor atual; campos desconhecidos são erro, para que um
// nome digitado errado não passe despercebido.
template <class T>
void load(const Json& json, T& value) {
    std::vector<std::string_view> known;
    auto visitor = [&](const char* name, auto& field) {
        known.emplace_back(name);
        const Json* source = json.find(name);
        if (!source) return;
        try {
            fromJson(*source, field);
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("{}: {}", name, error.what()));
        }
    };
    value.fields(visitor);
    for (const std::string& key : json.keys())
        if (std::ranges::find(known, key) == known.end())
            throw std::runtime_error(std::format("campo desconhecido \"{}\"", key));
}

template <class T>
void save(ByteWriter& out, const T& value) {
    auto visitor = [&](const char*, const auto& field) { write(out, field); };
    T copy = value;
    copy.fields(visitor);
}

template <class T>
void load(ByteReader& in, T& value) {
    auto visitor = [&](const char*, auto& field) { read(in, field); };
    value.fields(visitor);
}

// Muda se um campo mudar de nome, tipo ou ordem.
template <class T>
uint64_t schemaHash(uint64_t seed) {
    auto visitor = [&](const char* name, const auto& field) {
        seed = hashText(name, seed) * 31 + static_cast<uint64_t>(kindOf(field));
    };
    T value{};
    value.fields(visitor);
    return seed;
}

template <class T>
std::vector<Field> describe() {
    std::vector<Field> result;
    T value{};
    auto visitor = [&](const char* name, auto& field) {
        const auto offset = reinterpret_cast<const std::byte*>(&field) - reinterpret_cast<const std::byte*>(&value);
        result.push_back({name, kindOf(field), static_cast<size_t>(offset)});
    };
    value.fields(visitor);
    return result;
}

} // namespace eng::fields
