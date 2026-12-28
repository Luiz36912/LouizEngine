#include "check.h"

#include <engine/core/base64.h>
#include <engine/core/bytes.h>
#include <engine/core/cli.h>
#include <engine/core/file.h>
#include <engine/core/fixed_step.h>
#include <engine/core/json.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace eng;
using namespace std::chrono_literals;

namespace {

bool near(float a, float b) { return std::abs(a - b) < 1e-4f; }
bool near(Vec3 a, Vec3 b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); }

void fixedStep() {
    FixedStep clock(100, 4); // passo de 10 ms
    CHECK(clock.advance(9ms) == 0);
    CHECK(clock.untilNext() == 1ms);
    CHECK(clock.advance(1ms) == 1);
    CHECK(clock.advance(25ms) == 2);
    CHECK(clock.alpha() == 0.5);
    CHECK(clock.advance(1s) == 4); // limita a recuperação
    CHECK(clock.advance(0ms) == 0); // e descarta o excedente
    CHECK(throws<std::invalid_argument>([] { FixedStep invalid(0); }));
}

void commandLine() {
    std::array<char*, 4> argv{const_cast<char*>("app"), const_cast<char*>("--frames"), const_cast<char*>("12"),
                              const_cast<char*>("--bad")};
    const cli::Args args(argv);
    CHECK(cli::hasFlag(args, "--bad"));
    CHECK(!cli::hasFlag(args, "--none"));
    CHECK(cli::number(args, "--frames") == 12u);
    CHECK(!cli::number(args, "--none"));
    CHECK(throws<std::invalid_argument>([&] { cli::number(args, "--bad"); }));
}

void rotations() {
    const Quat aroundY = axisAngle({0, 1, 0}, radians(90));
    CHECK(near(rotate(aroundY, {1, 0, 0}), {0, 0, -1}));
    const Quat aroundX = axisAngle({1, 0, 0}, radians(90));
    const Vec3 v{0.3f, -2, 1.5f};
    CHECK(near(rotate(aroundY * aroundX, v), rotate(aroundY, rotate(aroundX, v))));
}

void matrices() {
    for (const Vec3 degrees : {Vec3{10, -160, -30}, Vec3{-80, 45, 120}, Vec3{90, 30, 0}, Vec3{}})
        CHECK(length(toEuler(fromEuler(degrees)) - degrees) < 0.05f);
    const Mat4 view = lookTo({1, 2, 3}, {1, 0, 0}, {0, 1, 0});
    const Vec4 ahead = view * Vec4{6, 2, 3, 1};
    CHECK(near({ahead.x, ahead.y, ahead.z}, {0, 0, -5}));

    const Mat4 projection = perspective(radians(90), 2, 0.5f);
    const Vec4 close = projection * Vec4{0, 0, -0.5f, 1};
    CHECK(near(close.z / close.w, 1));
    const Vec4 distant = projection * Vec4{0, 0, -1e6f, 1};
    CHECK(near(distant.z / distant.w, 0));
    const Vec4 corner = projection * Vec4{6, 3, -3, 1};
    CHECK(near(corner.x / corner.w, 1) && near(corner.y / corner.w, 1));

    const Mat4 ortho = orthographic(4, 2, 1, 11);
    CHECK(near((ortho * Vec4{4, 2, -1, 1}).z, 1));
    CHECK(near((ortho * Vec4{4, 2, -11, 1}).z, 0));
}

void json() {
    const std::string text = "{\n  \"a\": [1, -2.5, 0.1],\n  \"b\": {\"texto\": \"ação \\\"x\\\"\\n\"},\n"
                             "  \"c\": [\n    true,\n    \"" + std::string(110, 'x') + "\",\n    {}\n  ]\n}\n";
    const Json value = Json::parse(text);
    CHECK(value.dump() == text); // ida e volta sem mudar nada
    CHECK(value.at("a").at(1u).number() == -2.5);
    CHECK(value.at("b").at("texto").string() == "ação \"x\"\n");
    CHECK(!value.find("z"));
    CHECK(Json::parse("\"\\u00e7\\uD83D\\uDE00\"").string() == "ç😀");
    CHECK(Json(0.1f).dump() == "0.1\n");
    CHECK(Json(1e10f).real() == 1e10f);
    for (const char* bad : {"", "{", "[1,]", "{\"a\":1,\"a\":2}", "01x", "nul", "\"a", "[1] 2", "\"\\u12\"", "1e999"})
        CHECK(throws<std::runtime_error>([&] { Json::parse(bad); }));
    CHECK(throws<std::runtime_error>([] { Json::parse(std::string(100000, '[')); }));
    CHECK(throws<std::runtime_error>([] { Json(1.5).unsignedInteger(); }));
}

void base64() {
    const auto bytes = [](std::string_view text) { return std::as_bytes(std::span(text)); };
    for (const auto& [plain, coded] : {std::pair<std::string_view, std::string_view>{"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foobar", "Zm9vYmFy"}}) {
        const auto back = fromBase64(coded);
        CHECK(toBase64(bytes(plain)) == coded && back && std::ranges::equal(*back, bytes(plain)));
    }
    std::vector<std::byte> all(256);
    for (size_t i = 0; i < all.size(); ++i) all[i] = static_cast<std::byte>(i);
    CHECK(fromBase64(toBase64(all)) == all);
    for (const char* wrong : {"Zg", "Zg=", "Z===", "Zm9*", "Zg==Zg==", "=m9v"}) CHECK(!fromBase64(wrong));
}

void bytes() {
    ByteWriter out;
    out.u16(0x1234);
    out.u64(0x0102030405060708);
    out.f32(-1.5f);
    out.text("olá");
    CHECK(std::to_integer<int>(out.data()[0]) == 0x34); // little-endian em qualquer máquina
    ByteReader in(out.data());
    CHECK(in.u16() == 0x1234 && in.u64() == 0x0102030405060708 && in.f32() == -1.5f && in.text() == "olá");
    CHECK(!in.failed() && in.remaining() == 0);
    CHECK(in.u32() == 0 && in.failed());

    ByteWriter invalid;
    invalid.f32(std::numeric_limits<float>::quiet_NaN());
    ByteReader reader(invalid.data());
    reader.f32();
    CHECK(reader.failed());
}

void paths() {
    const std::filesystem::path root = "jogo";
    CHECK(resolveInside(root, "models/a.glb") == root / "models" / "a.glb");
    for (const char* bad : {"", "../x", "a/../../x", "/etc/passwd", "C:/x", "a\\b"})
        CHECK(throws<std::runtime_error>([&] { resolveInside(root, bad); }));
}

void stringIds() {
    const StringId a("alfa");
    CHECK(a == StringId(std::string("al") + "fa") && a != StringId("beta"));
    CHECK(a.text() == "alfa" && StringId().empty() && StringId("") == StringId());
}

} // namespace

int main() {
    json();
    base64();
    bytes();
    paths();
    stringIds();
    fixedStep();
    commandLine();
    rotations();
    matrices();
    return testResult();
}
