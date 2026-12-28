#include <engine/animation/pose_data.h>

#include <engine/core/bytes.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <stdexcept>
#include <string>

namespace eng {
namespace {
constexpr size_t kTurn = 4, kPlace = 7, kSize = 10; // números por parte: só o giro; ele e o lugar; os dois e o tamanho
constexpr size_t kMostBytes = 700; // o estado inteiro de uma entidade precisa caber em um pacote de rede, e ela tem outros componentes
constexpr float kWhole = 32767;    // o maior número de 16 bits com sinal
constexpr float kTurnUnit = 0.5f * std::numbers::sqrt2_v<float> / 16383; // tirando a maior, nenhuma parte de um giro passa de raiz de 1/2
constexpr float kShapeUnit = 1.0f / 4096;

// No começo dos dados de uma pose.
enum Contents : uint8_t { kPlaces = 1, kSizes = 2 };
// O tamanho de cada parte, em 2 bits.
enum class Size : uint8_t { Rest, Gone, Even, Free }; // o de repouso; zero; um número; um por eixo

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

void requireFinite(std::span<const float> numbers, const char* what) {
    if (!std::ranges::all_of(numbers, [](float value) { return std::isfinite(value); })) refuse(std::format("{} tem um número inválido", what));
}

// 48 bits: três partes de 15 bits, e qual ficou de fora, a maior, que sai das outras.
void writeTurn(ByteWriter& out, const float* q) {
    const float size = std::hypot(std::hypot(q[0], q[1]), std::hypot(q[2], q[3]));
    std::array<float, 4> turn{0, 0, 0, 1}; // um giro sem tamanho é nenhum giro
    if (size > 0)
        for (size_t i = 0; i < 4; ++i) turn[i] = q[i] / size;
    const auto left = static_cast<size_t>(std::ranges::max_element(turn, {}, [](float value) { return std::abs(value); }) - turn.begin());
    const float side = turn[left] < 0 ? -1.0f : 1.0f; // um giro e o seu oposto são o mesmo
    uint64_t bits = left;
    for (size_t i = 0; i < 4; ++i)
        if (i != left) bits = bits << 15 | static_cast<uint64_t>(std::clamp(std::lround(turn[i] * side / kTurnUnit), -16383L, 16383L) + 16383);
    out.u32(static_cast<uint32_t>(bits));
    out.u16(static_cast<uint16_t>(bits >> 32));
}

Quat readTurn(ByteReader& in) {
    const uint32_t low = in.u32();
    uint64_t bits = uint64_t{in.u16()} << 32 | low;
    std::array<float, 4> turn{};
    const auto left = static_cast<size_t>(bits >> 45 & 3);
    float rest = 1;
    for (size_t i = 4; i-- > 0;) {
        if (i == left) continue;
        turn[i] = static_cast<float>(static_cast<int>(bits & 0x7FFF) - 16383) * kTurnUnit;
        rest -= turn[i] * turn[i];
        bits >>= 15;
    }
    turn[left] = std::sqrt(std::max(rest, 0.0f));
    return normalize(Quat{turn[0], turn[1], turn[2], turn[3]});
}

// Três números de 16 bits, em partes do maior de todos.
void writeThree(ByteWriter& out, const float* values, float unit) {
    for (size_t i = 0; i < 3; ++i)
        out.u16(static_cast<uint16_t>(static_cast<int16_t>(unit > 0 ? std::clamp(std::lround(values[i] / unit), -32767L, 32767L) : 0)));
}
float readOne(ByteReader& in, float unit) { return static_cast<float>(static_cast<int16_t>(in.u16())) * unit; }
Vec3 readThree(ByteReader& in, float unit) {
    const float x = readOne(in, unit), y = readOne(in, unit), z = readOne(in, unit);
    return {x, y, z};
}

Size sizeOf(const float* size) {
    if (size[0] != size[1] || size[1] != size[2]) return Size::Free;
    return size[0] == 1 ? Size::Rest : size[0] == 0 ? Size::Gone : Size::Even;
}

// O que os dados não dizem fica como em repouso. Devolve quantos números havia por parte; 0 = não são deste modelo.
size_t unpack(std::span<const std::byte> data, Pose& pose) {
    if (pose.empty() || data.empty()) return 0;
    ByteReader in(data);
    const uint8_t contents = in.u8();
    const bool places = (contents & kPlaces) != 0;
    const float unit = places ? in.f32() : 0;
    for (NodePose& node : pose) {
        node.rotation = readTurn(in);
        if (places) node.position = readThree(in, unit);
    }
    if (contents & kSizes) {
        const float step = in.f32();
        const std::span<const std::byte> kinds = in.bytes((pose.size() + 3) / 4);
        for (size_t i = 0; i < pose.size() && !in.failed(); ++i) {
            Vec3 size{1, 1, 1};
            switch (static_cast<Size>(std::to_integer<uint8_t>(kinds[i / 4]) >> i % 4 * 2 & 3)) {
            case Size::Rest: break;
            case Size::Gone: size = {}; break;
            case Size::Even: size = Vec3{1, 1, 1} * readOne(in, step); break;
            case Size::Free: size = readThree(in, step); break;
            }
            pose[i].scale = pose[i].scale * size;
        }
    }
    return in.failed() || in.remaining() > 0 ? 0 : places ? kPlace : kTurn;
}
} // namespace

std::vector<std::byte> packPose(std::span<const float> numbers, size_t parts) {
    const size_t each = parts ? numbers.size() / parts : 0;
    if (parts == 0 || numbers.size() % parts != 0 || (each != kTurn && each != kPlace && each != kSize))
        refuse(std::format("a pose tem {} números, e o modelo, {} partes: são 7 por parte (giro x y z w e lugar x y z), 10 (e o tamanho x y z) ou 4 (só o giro)", numbers.size(), parts));
    requireFinite(numbers, "a pose");
    const auto largest = [&](size_t first) {
        float most = 0;
        for (size_t i = 0; i < numbers.size(); i += each)
            for (size_t k = first; k < first + 3; ++k) most = std::max(most, std::abs(numbers[i + k]));
        return most / kWhole;
    };
    const bool places = each >= kPlace;
    bool sizes = false;
    if (each == kSize)
        for (size_t i = 0; i < numbers.size(); i += each) sizes |= sizeOf(&numbers[i + kPlace]) != Size::Rest;
    ByteWriter out;
    out.u8(static_cast<uint8_t>((places ? kPlaces : 0) | (sizes ? kSizes : 0)));
    const float unit = places ? largest(kTurn) : 0;
    if (places) out.f32(unit);
    for (size_t i = 0; i < numbers.size(); i += each) {
        writeTurn(out, &numbers[i]);
        if (places) writeThree(out, &numbers[i + kTurn], unit);
    }
    if (sizes) {
        const float step = largest(kPlace);
        out.f32(step);
        std::vector<std::byte> kinds((parts + 3) / 4);
        for (size_t i = 0; i < parts; ++i)
            kinds[i / 4] |= static_cast<std::byte>(static_cast<unsigned>(sizeOf(&numbers[i * each + kPlace])) << i % 4 * 2);
        out.bytes(kinds);
        for (size_t i = 0; i < parts; ++i) {
            const float* size = &numbers[i * each + kPlace];
            if (sizeOf(size) == Size::Free) writeThree(out, size, step);
            if (sizeOf(size) == Size::Even) out.u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(size[0] / step))));
        }
    }
    if (out.size() > kMostBytes)
        refuse(std::format("{} partes são demais para uma pose: ela ocupa {} bytes, e o limite é {}. São 12 por parte com o lugar, 6 só com o giro, e mais 2 ou 6 se ela tem um tamanho só dela", parts, out.size(), kMostBytes));
    return {out.data().begin(), out.data().end()};
}

bool placePose(const Rig& rig, std::span<const std::byte> data, bool relative, std::vector<Mat3x4>& nodes,
               std::span<const std::byte> before, float mix) {
    Pose pose;
    restPose(rig, pose);
    Pose from = pose;
    const size_t numbers = unpack(data, pose);
    if (numbers == 0) return false;
    if (mix < 1 && unpack(before, from) == numbers) {
        blendPose(rig, from, pose, mix);
        pose = std::move(from);
    }
    nodes.resize(rig.nodes.size());
    if (relative) {
        placeNodes(rig, pose, nodes);
        return true;
    }
    std::vector<Vec3> sizes(nodes.size()); // em repouso
    for (size_t i = 0; i < nodes.size(); ++i) {
        const RigNode& node = rig.nodes[i];
        const bool root = node.parent < 0;
        const size_t above = root ? 0 : static_cast<size_t>(node.parent);
        const Vec3 outer = root ? Vec3{1, 1, 1} : sizes[above];
        sizes[i] = outer * node.rest.scale;
        const Vec3 at = numbers == kPlace || root ? pose[i].position : transformPoint(nodes[above], node.rest.position);
        nodes[i] = composeAffine(at, pose[i].rotation, outer * pose[i].scale);
    }
    return true;
}

std::vector<std::byte> packShapes(std::span<const float> weights, size_t shapes) {
    if (weights.size() > shapes) refuse(std::format("são {} pesos, e o modelo tem {} formas", weights.size(), shapes));
    requireFinite(weights, "a lista de formas");
    ByteWriter out;
    for (size_t i = 0; i < shapes; ++i) {
        const float weight = i < weights.size() ? weights[i] / kShapeUnit : 0;
        if (std::abs(weight) > kWhole) refuse(std::format("o peso de uma forma vai de -8 a 8, e não {}", weights[i]));
        out.u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(weight))));
    }
    return {out.data().begin(), out.data().end()};
}

void readShapes(const Rig& rig, std::span<const std::byte> data, std::span<float> weights, std::span<const std::byte> before, float mix) {
    const auto fits = [&](std::span<const std::byte> bytes) { return bytes.size() == rig.shapes.size() * 2; };
    if (!fits(data)) {
        for (size_t i = 0; i < weights.size(); ++i) weights[i] = rig.shapes[i].rest;
        return;
    }
    ByteReader in(data), old(mix < 1 && fits(before) ? before : data);
    for (float& weight : weights) {
        const float from = readOne(old, kShapeUnit), to = readOne(in, kShapeUnit);
        weight = from + (to - from) * mix;
    }
}

std::vector<std::byte> packTints(std::span<const uint32_t> colors) {
    std::vector<std::byte> marks((colors.size() + 7) / 8);
    ByteWriter list;
    for (size_t i = 0; i < colors.size(); ++i) {
        if (colors[i] == kNoTint) continue;
        marks[i / 8] |= static_cast<std::byte>(1u << i % 8);
        for (const int shift : {16, 8, 0}) list.u8(static_cast<uint8_t>(colors[i] >> shift));
    }
    if (list.size() == 0) return {};
    marks.insert(marks.end(), list.data().begin(), list.data().end());
    if (marks.size() > kMostBytes) refuse(std::format("são partes demais com cor própria: ocupam {} bytes, e o limite é {}", marks.size(), kMostBytes));
    return marks;
}

std::vector<uint32_t> readTints(std::span<const std::byte> data, size_t parts) {
    ByteReader in(data);
    const std::span<const std::byte> marks = in.bytes((parts + 7) / 8);
    if (in.failed() || data.empty()) return {};
    std::vector<uint32_t> colors(parts, kNoTint);
    for (size_t i = 0; i < parts; ++i) {
        if (!(std::to_integer<unsigned>(marks[i / 8]) >> i % 8 & 1)) continue;
        const uint32_t red = in.u8(), green = in.u8(), blue = in.u8();
        colors[i] = red << 16 | green << 8 | blue;
    }
    return in.failed() || in.remaining() > 0 ? std::vector<uint32_t>{} : colors;
}

} // namespace eng
