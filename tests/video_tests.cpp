#include "check.h"

#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/video/avi.h>
#include <engine/video/cinepak.h>
#include <engine/video/movie.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <random>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace eng;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<std::byte>;

const fs::path kFolder = fs::absolute("video_tests_files");
const fs::path kDemo = fs::path(DEMO_ASSETS) / "videos" / "intro.avi";

// Cinepak: os números vêm com o byte maior antes.
void put(Bytes& out, uint32_t value, int size) {
    for (int i = size - 1; i >= 0; --i) out.push_back(static_cast<std::byte>(value >> (i * 8)));
}
Bytes chunk(uint32_t kind, const Bytes& body) {
    Bytes out;
    put(out, kind, 1);
    put(out, static_cast<uint32_t>(body.size() + 4), 3);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
// Um quadro com uma faixa da largura toda.
Bytes cinepak(uint32_t width, uint32_t height, const std::vector<Bytes>& chunks) {
    size_t size = 12;
    for (const Bytes& part : chunks) size += part.size();
    Bytes out;
    put(out, 0, 1);
    put(out, static_cast<uint32_t>(size + 10), 3);
    put(out, width, 2);
    put(out, height, 2);
    put(out, 1, 2);
    put(out, 0x1000, 2);
    put(out, static_cast<uint32_t>(size), 2);
    put(out, 0, 4);
    put(out, height, 2);
    put(out, width, 2);
    for (const Bytes& part : chunks) out.insert(out.end(), part.begin(), part.end());
    return out;
}
Bytes bytes(std::initializer_list<int> values) {
    Bytes out;
    for (const int value : values) out.push_back(static_cast<std::byte>(value));
    return out;
}
// Tudo de um cinza só.
Bytes gray(int light) { return cinepak(8, 4, {chunk(0x26, bytes({light, light, light, light})), chunk(0x32, bytes({0, 0}))}); }

int channel(const ImageData& image, uint32_t x, uint32_t y, int which) {
    return std::to_integer<int>(image.rgba[(size_t{y} * image.size.width + x) * 4 + static_cast<size_t>(which)]);
}

void cinepakImages() {
    CinepakDecoder decoder({8, 4});
    CHECK(channel(decoder.image(), 0, 0, 0) == 0 && channel(decoder.image(), 7, 3, 3) == 255);

    // Um bloco por cor, com cada ponto valendo 2 x 2.
    decoder.decode(cinepak(8, 4, {chunk(0x22, bytes({10, 20, 30, 40, 0, 0, 100, 100, 100, 100, 0, 50})), chunk(0x32, bytes({0, 1}))}));
    const ImageData& image = decoder.image();
    CHECK(channel(image, 1, 1, 0) == 10 && channel(image, 2, 0, 0) == 20 && channel(image, 0, 2, 0) == 30 && channel(image, 3, 3, 0) == 40);
    CHECK(channel(image, 5, 1, 0) == 200 && channel(image, 5, 1, 1) == 50 && channel(image, 5, 1, 2) == 100); // avermelhado

    // Só o segundo bloco muda, ponto a ponto; o primeiro fica.
    decoder.decode(cinepak(8, 4, {chunk(0x24, bytes({1, 2, 3, 4})), chunk(0x31, bytes({0x60, 0, 0, 0, 0, 0, 0, 0}))}));
    CHECK(channel(image, 1, 1, 0) == 10 && channel(image, 3, 3, 0) == 40);
    CHECK(channel(image, 4, 0, 0) == 1 && channel(image, 5, 0, 0) == 2 && channel(image, 4, 1, 0) == 3 && channel(image, 7, 3, 0) == 4);

    // Do livro de cores, só a segunda muda.
    decoder.decode(cinepak(8, 4, {chunk(0x27, bytes({0x40, 0, 0, 0, 90, 90, 90, 90})), chunk(0x32, bytes({0, 1}))}));
    CHECK(channel(image, 1, 1, 0) == 10 && channel(image, 5, 1, 0) == 90);

    CHECK(throws<std::runtime_error>([&] { decoder.decode({}); }));
    Bytes cut = gray(7);
    cut.resize(cut.size() - 1);
    CHECK(throws<std::runtime_error>([&] { decoder.decode(cut); }));

    // Tamanho que não é múltiplo de 4: os blocos passam da borda.
    CinepakDecoder odd({5, 3});
    odd.decode(cinepak(5, 4, {chunk(0x26, bytes({9, 9, 9, 9})), chunk(0x32, bytes({0, 0}))}));
    CHECK(channel(odd.image(), 4, 2, 0) == 9);
}

void tag(ByteWriter& out, std::string_view name) { out.bytes(std::as_bytes(std::span(name))); }
void block(ByteWriter& out, std::string_view name, std::span<const std::byte> body) {
    tag(out, name);
    out.u32(static_cast<uint32_t>(body.size()));
    out.bytes(body);
    if (body.size() % 2 != 0) out.u8(0);
}
void list(ByteWriter& out, std::string_view name, std::string_view kind, const ByteWriter& body) {
    tag(out, name);
    out.u32(static_cast<uint32_t>(body.size() + 4));
    tag(out, kind);
    out.bytes(body.data());
}
void stream(ByteWriter& out, std::string_view kind, uint32_t rate, const ByteWriter& format) {
    ByteWriter header, body;
    tag(header, kind);
    for (int i = 0; i < 4; ++i) header.u32(0);
    header.u32(1);
    header.u32(rate);
    block(body, "strh", header.data());
    block(body, "strf", format.data());
    list(out, "LIST", "strl", body);
}
// 8 x 4 a 10 quadros por segundo; o som, se houver, tem 8000 bytes por segundo.
Bytes avi(const std::vector<Bytes>& frames, uint32_t soundBytes, std::string_view codec = "cvid") {
    ByteWriter format, wave, streams, pieces, body, file;
    for (const uint32_t value : {40u, 8u, 4u, 24u << 16 | 1}) format.u32(value);
    tag(format, codec);
    for (int i = 0; i < 5; ++i) format.u32(0);
    stream(streams, "vids", 10, format);
    if (soundBytes > 0) {
        wave.u32(1 << 16 | 1); // PCM, um canal
        wave.u32(8000);
        wave.u32(8000);
        wave.u32(8 << 16 | 1);
        stream(streams, "auds", 8000, wave);
    }
    for (const Bytes& frame : frames) block(pieces, "00dc", frame);
    if (soundBytes > 0) block(pieces, "01wb", Bytes(soundBytes, std::byte{128}));
    list(body, "LIST", "hdrl", streams);
    list(body, "LIST", "movi", pieces);
    list(file, "RIFF", "AVI ", body);
    return {file.data().begin(), file.data().end()};
}
fs::path save(const char* name, const Bytes& data) {
    fs::create_directories(kFolder);
    const fs::path file = kFolder / name;
    writeTextFile(file, {reinterpret_cast<const char*>(data.data()), data.size()});
    return file;
}

void files() {
    AviFile file(save("um.avi", avi({gray(10), {}, gray(30)}, 4001)));
    CHECK(file.size().width == 8 && file.size().height == 4 && file.frameRate() == 10 && file.frameCount() == 3 && file.codec() == "CVID");
    CHECK(file.frame(0) == gray(10) && file.frame(1).empty() && file.frame(2) == gray(30));
    CHECK(file.soundSeconds() > 0.5 && file.soundSeconds() < 0.51);
    const Bytes sound = file.sound();
    CHECK(sound.size() == 12 + 8 + 16 + 8 + 4001 && sound[0] == std::byte{'R'} && sound.back() == std::byte{128});

    AviFile mute(save("mudo.avi", avi({gray(10)}, 0)));
    CHECK(mute.soundSeconds() == 0 && mute.sound().empty());

    AviFile demo(kDemo);
    CHECK(demo.size().width == 640 && demo.size().height == 360 && demo.codec() == "MJPG" && demo.frameCount() == 216 && demo.soundSeconds() > 8.9);

    CHECK(throws<std::runtime_error>([] { AviFile(kFolder / "nada.avi"); }));
    CHECK(throws<std::runtime_error>([] { AviFile(save("texto.avi", bytes({'o', 'i'}))); }));
    CHECK(throws<std::runtime_error>([] { AviFile(save("vazio.avi", avi({}, 0))); })); // sem quadros
}

// Dados errados podem dar erro ou imagem errada, mas nada além disso.
void damaged() {
    std::mt19937 random(7);
    const Bytes good = avi({gray(10), gray(20), gray(30)}, 100);
    const auto open = [](const Bytes& data) {
        try {
            AviFile file(save("ruim.avi", data));
            for (uint32_t i = 0; i < file.frameCount(); ++i) file.frame(i);
            file.sound();
        } catch (const std::runtime_error&) {
        }
    };
    for (size_t size = 0; size < good.size(); size += 7) open({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)});
    for (int i = 0; i < 150; ++i) {
        Bytes bad = good;
        for (int change = 0; change < 3; ++change) bad[random() % bad.size()] = static_cast<std::byte>(random());
        open(bad);
    }
    CinepakDecoder decoder({8, 4});
    for (int i = 0; i < 20000; ++i) {
        Bytes bad = cinepak(8, 4, {chunk(0x23, bytes({0x7F, 1, 2, 3, 4, 5, 6, 7})), chunk(0x31, bytes({0x7F, 1, 2, 3, 4, 5, 6, 7, 8}))});
        for (int change = 0; change < 2; ++change) bad[random() % bad.size()] = static_cast<std::byte>(random());
        try {
            decoder.decode(bad);
        } catch (const std::runtime_error&) {
        }
    }
}

bool settled(const Movie& movie) {
    for (int i = 0; i < 1000 && movie.state() == Movie::State::Opening; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return movie.state() == Movie::State::Ready;
}
// O tom depois de esperar o quadro deste momento; -1 se a imagem não mudou.
int lightAt(Movie& movie, double time, int expected) {
    int light = -1;
    for (int i = 0; i < 1000 && light != expected; ++i) {
        if (const ImageData* image = movie.imageAt(time)) light = channel(*image, 0, 0, 0);
        else std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return light;
}

void playing() {
    const fs::path file = save("filme.avi", avi({gray(10), gray(20), gray(30), gray(40)}, 4800)); // 0,4 s de imagem e 0,6 s de som
    Movie once(file);
    CHECK(settled(once) && once.size().width == 8 && once.seconds() > 0.59 && once.seconds() < 0.61);
    CHECK(once.takeSound().size() > 4800 && once.takeSound().empty());
    CHECK(lightAt(once, 0, 10) == 10 && once.imageAt(0.05) == nullptr);
    CHECK(lightAt(once, 0.1, 20) == 20 && lightAt(once, 0.35, 40) == 40);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(once.imageAt(5) == nullptr); // terminou: fica a última

    Movie again(file, true);
    CHECK(settled(again) && lightAt(again, 0.3, 40) == 40 && again.imageAt(0.55) == nullptr); // espera o som
    CHECK(lightAt(again, 0.6, 10) == 10 && lightAt(again, 6.2, 30) == 30);

    // Fotos independentes: dá para pular para o meio e para o fim.
    Movie demo(kDemo);
    CHECK(settled(demo) && demo.seconds() > 8.9 && demo.seconds() < 9.1);
    CHECK(demo.imageAt(0) != nullptr);
    const ImageData* late = nullptr;
    for (int i = 0; i < 1000 && late == nullptr; ++i) {
        late = demo.imageAt(8.5);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(late != nullptr && late->rgba.size() == size_t{640} * 360 * 4);

    // Um quadro ruim no meio não acaba com o vídeo.
    Movie scratched(save("riscado.avi", avi({gray(10), bytes({1, 2, 3}), gray(30)}, 0)));
    CHECK(settled(scratched) && lightAt(scratched, 0.2, 30) == 30);

    Movie wrong(save("outro.avi", avi({gray(10)}, 0, "H264")));
    CHECK(!settled(wrong) && wrong.state() == Movie::State::Failed);
    Movie closed(kDemo, true); // fechar enquanto abre não pode travar

    checkMovie(kDemo);
    checkMovie(file);
    CHECK(throws<std::runtime_error>([] { checkMovie(kFolder / "outro.avi"); }));
    CHECK(throws<std::runtime_error>([] { checkMovie(kFolder / "texto.avi"); }));
}

} // namespace

int main() {
    fs::remove_all(kFolder);
    cinepakImages();
    files();
    damaged();
    playing();
    fs::remove_all(kFolder);
    return testResult();
}
