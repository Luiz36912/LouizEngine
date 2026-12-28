#include <engine/scene/fields.h>

#include <charconv>
#include <cmath>
#include <initializer_list>
#include <system_error>

namespace eng::fields {
namespace {

Json numbers(std::initializer_list<float> values) {
    Json array = Json::array();
    for (const float value : values) array.push(value);
    return array;
}

void expectSize(const Json& json, size_t size) {
    if (!json.isArray() || json.items().size() != size)
        throw std::runtime_error(std::format("esperada uma lista de {} números", size));
}

} // namespace

Json toJson(bool value) { return value; }
Json toJson(float value) { return value; }
Json toJson(int32_t value) { return value; }
Json toJson(uint32_t value) { return value; }
Json toJson(StringId value) { return value.text(); }
Json toJson(Vec3 value) { return numbers({value.x, value.y, value.z}); }
Json toJson(Quat value) { return numbers({value.x, value.y, value.z, value.w}); }
Json toJson(Color8 value) {
    if (value.a == 255) return std::format("#{:02X}{:02X}{:02X}", value.r, value.g, value.b);
    return std::format("#{:02X}{:02X}{:02X}{:02X}", value.r, value.g, value.b, value.a);
}

Json toJson(const Json& value) { return value; }

void fromJson(const Json& json, bool& value) { value = json.boolean(); }
void fromJson(const Json& json, float& value) { value = json.real(); }
void fromJson(const Json& json, int32_t& value) { value = json.integer(); }
void fromJson(const Json& json, uint32_t& value) { value = json.unsignedInteger(); }
void fromJson(const Json& json, StringId& value) { value = StringId(json.string()); }
void fromJson(const Json& json, Vec3& value) {
    expectSize(json, 3);
    value = {json.at(0u).real(), json.at(1u).real(), json.at(2u).real()};
}
void fromJson(const Json& json, Quat& value) {
    if (json.isArray() && json.items().size() == 3) {
        Vec3 degrees;
        fromJson(json, degrees);
        value = fromEuler(degrees);
        return;
    }
    expectSize(json, 4);
    const Quat raw{json.at(0u).real(), json.at(1u).real(), json.at(2u).real(), json.at(3u).real()};
    const float squared = raw.x * raw.x + raw.y * raw.y + raw.z * raw.z + raw.w * raw.w;
    if (std::abs(squared - 1) > 0.01f) throw std::runtime_error("a rotação precisa ser um quatérnio unitário");
    value = raw;
}
void fromJson(const Json& json, Color8& value) {
    const std::string& text = json.string();
    uint32_t number = 0;
    const char* end = text.data() + text.size();
    const bool sized = (text.size() == 7 || text.size() == 9) && text[0] == '#';
    const auto parsed = sized ? std::from_chars(text.data() + 1, end, number, 16) : std::from_chars_result{};
    if (!sized || parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("esperada uma cor \"#RRGGBB\"");
    if (text.size() == 7) number = number << 8 | 0xFF;
    value = {static_cast<uint8_t>(number >> 24), static_cast<uint8_t>(number >> 16), static_cast<uint8_t>(number >> 8),
             static_cast<uint8_t>(number)};
}

void fromJson(const Json& json, Json& value) { value = json; }

Json toJson(const Blob& value) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text;
    for (const std::byte byte : value.bytes()) (text += kDigits[std::to_integer<size_t>(byte >> 4)]) += kDigits[std::to_integer<size_t>(byte & std::byte{15})];
    return Json(std::move(text));
}

void fromJson(const Json& json, Blob& value) {
    const std::string& text = json.string();
    const auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a') + 10;
        throw std::runtime_error("esperava algarismos hexadecimais");
    };
    if (text.size() % 2) throw std::runtime_error("faltou um algarismo hexadecimal");
    std::vector<std::byte> data(text.size() / 2);
    for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::byte>(digit(text[i * 2]) << 4 | digit(text[i * 2 + 1]));
    value = Blob(std::move(data));
}

void write(ByteWriter& out, bool value) { out.u8(value ? 1 : 0); }
void write(ByteWriter& out, float value) { out.f32(value); }
void write(ByteWriter& out, int32_t value) { out.u32(static_cast<uint32_t>(value)); }
void write(ByteWriter& out, uint32_t value) { out.u32(value); }
void write(ByteWriter& out, StringId value) { out.text(value.text()); }
void write(ByteWriter& out, Vec3 value) {
    for (const float part : {value.x, value.y, value.z}) out.f32(part);
}
void write(ByteWriter& out, Quat value) {
    for (const float part : {value.x, value.y, value.z, value.w}) out.f32(part);
}
void write(ByteWriter& out, Color8 value) { out.u32(value.packed()); }
void write(ByteWriter& out, const Blob& value) {
    if (value.bytes().size() > 0xFFFF) throw std::length_error("dados binários grandes demais");
    out.u16(static_cast<uint16_t>(value.bytes().size()));
    out.bytes(value.bytes());
}

void read(ByteReader& in, bool& value) { value = in.u8() != 0; }
void read(ByteReader& in, float& value) { value = in.f32(); }
void read(ByteReader& in, int32_t& value) { value = static_cast<int32_t>(in.u32()); }
void read(ByteReader& in, uint32_t& value) { value = in.u32(); }
void read(ByteReader& in, StringId& value) { value = StringId(in.text()); }
void read(ByteReader& in, Vec3& value) {
    for (float* part : {&value.x, &value.y, &value.z}) *part = in.f32();
}
void read(ByteReader& in, Quat& value) {
    for (float* part : {&value.x, &value.y, &value.z, &value.w}) *part = in.f32();
}
void read(ByteReader& in, Color8& value) { value = Color8::fromPacked(in.u32()); }
void read(ByteReader& in, Blob& value) { value = Blob(in.bytes(in.u16())); }

} // namespace eng::fields
