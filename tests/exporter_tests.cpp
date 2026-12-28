#include "check.h"

#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/platform/image.h>
#include <exporter/exporter.h>
#include <program.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace eng;
namespace fs = std::filesystem;

namespace {

const fs::path kFolder = fs::absolute("exporter_tests_files");
const fs::path kGame = kFolder / "jogo";
const fs::path kPrograms = kFolder / "programas";

// Um .exe de mentira: só o cabeçalho que hideConsole() lê.
std::vector<std::byte> fakeProgram(uint8_t subsystem) {
    std::vector<std::byte> data(512);
    data[0] = std::byte{'M'};
    data[1] = std::byte{'Z'};
    data[0x3C] = std::byte{0x80};
    data[0x80] = std::byte{'P'};
    data[0x81] = std::byte{'E'};
    data[0x80 + 92] = std::byte{subsystem};
    return data;
}
void writeBytes(const fs::path& file, std::span<const std::byte> data) {
    fs::create_directories(file.parent_path());
    writeTextFile(file, {reinterpret_cast<const char*>(data.data()), data.size()});
}
void writeText(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    writeTextFile(file, text);
}

void prepare() {
    fs::remove_all(kFolder);
    fs::create_directories(kFolder);
    fs::copy(DEMO_GAME, kGame, fs::copy_options::recursive);
    // Sem .exe no nome, para não mexer no ícone de um programa de mentira.
    writeBytes(kPrograms / "client", fakeProgram(3));
    writeBytes(kPrograms / "server", fakeProgram(3));
    writeText(kPrograms / "shaders" / "scene.spv", "s");
    writeText(kPrograms / "fonts" / "ui.ttf", "f");
    writeText(kPrograms / "licenses.txt", "l");
}

std::string failure(const ExportOptions& options) {
    try {
        exportGame(options);
        return {};
    } catch (const std::runtime_error& error) {
        return error.what();
    }
}

void exporting() {
    prepare();
    writeText(kGame / "assets" / "models" / "fonte.blend", "x");
    const ExportOptions options{.game = kGame, .output = kFolder / "saida", .programs = kPrograms, .server = true};
    const ExportResult result = exportGame(options);
    CHECK(result.folder == kFolder / "saida" / fromUtf8("Demonstração") && fs::exists(result.program));
    CHECK(readFile(result.program) == fakeProgram(2)); // sem console
    CHECK(readFile(result.folder / fromUtf8("Demonstração Servidor")) == fakeProgram(3));
    for (const char* file : {"game/game.json", "game/input.json", "game/icon.png", "game/scenes/main.json", "game/scenes/cave.json", "game/objects/coin.json", "game/ui/hud.json",
                             "game/scripts/score.luau", "game/assets/models/person.glb", "game/assets/terrains/valley.terrain", "game/assets/videos/intro.avi",
                             "game/assets/videos/intro.en.srt", "shaders/scene.spv", "fonts/ui.ttf",
                             "licenses.txt"})
        CHECK(fs::exists(result.folder / file));
    CHECK(!fs::exists(result.folder / "game/assets/models/fonte.blend"));
    CHECK(result.warnings.size() == 1 && result.warnings[0].find("fonte.blend") != std::string::npos);
    CHECK(result.files > 25 && result.bytes > 100'000);

    // De novo: some o que saiu do jogo e fica o que é de quem usa a pasta.
    writeText(result.folder / "saves" / "demo" / "world.json", "progresso");
    writeText(result.folder / "game" / "scripts" / "velho.luau", "x");
    exportGame(options);
    CHECK(fs::exists(result.folder / "saves/demo/world.json") && !fs::exists(result.folder / "game/scripts/velho.luau"));

    // Uma pasta que não veio daqui nunca é tocada.
    const fs::path other = kFolder / "outra" / fromUtf8("Demonstração");
    writeText(other / "game" / "importante.txt", "meu");
    CHECK(failure({.game = kGame, .output = kFolder / "outra", .programs = kPrograms}).find("já existe") != std::string::npos);
    CHECK(readTextFile(other / "game" / "importante.txt") == "meu");
    CHECK(!failure({.game = kGame, .output = kGame / "assets", .programs = kPrograms}).empty());
    CHECK(!failure({.game = kGame, .output = kFolder / "saida", .programs = kFolder}).empty());
}

void checking() {
    prepare();
    const GameProblems clean = checkGame(kGame);
    for (const std::string& error : clean.errors) std::printf("%s\n", error.c_str());
    for (const std::string& warning : clean.warnings) std::printf("%s\n", warning.c_str());
    CHECK(clean.errors.empty() && clean.warnings.empty());

    const auto mentions = [](const std::vector<std::string>& list, std::string_view text) {
        return std::ranges::any_of(list, [&](const std::string& item) { return item.find(text) != std::string::npos; });
    };
    fs::remove(kGame / "assets" / "models" / "sphere.glb");                                                   // usado na cena
    fs::rename(kGame / "assets" / "sounds" / "coin.wav", kGame / "assets" / "sounds" / "Coin2.wav");          // e em um script
    writeText(kGame / "scripts" / "ruim.luau", "local a = \n");
    writeText(kGame / "scripts" / "nomes.luau", "world.playSound(\"sounds/coin2.wav\", vector.zero)\n");
    writeText(kGame / "icon.png", "nada");
    writeText(kGame / "assets" / "videos" / "intro.srt", "1\nfala sem tempo\n");
    writeText(kGame / "assets" / "videos" / "intro.avi", "nada");
    const GameProblems problems = checkGame(kGame);
    CHECK(mentions(problems.errors, "models/sphere.glb") && mentions(problems.errors, "ruim.luau:2") && mentions(problems.errors, "icon.png"));
    CHECK(mentions(problems.errors, "intro.srt: linha 2") && mentions(problems.errors, "intro.avi: não é um arquivo AVI"));
    CHECK(mentions(problems.warnings, "sounds/coin.wav") && mentions(problems.warnings, "maiúsculas"));
    CHECK(failure({.game = kGame, .output = kFolder / "saida2", .programs = kPrograms}).find("sphere.glb") != std::string::npos);
    CHECK(!fs::exists(kFolder / "saida2"));

    // Uma cena que não é a primeira, um original e o nome de um deles em um script.
    prepare();
    writeText(kGame / "scenes" / "outra.json", R"({"version": 1, "entities": [{"components": {"Nada": {}}}]})");
    writeText(kGame / "objects" / "ruim.json", R"({"version": 1, "entities": [{"components": {"Model": {"asset": "models/nada.glb"}, "Light": {"x": 1}}}]})");
    writeText(kGame / "scripts" / "cria.luau", "world.create(\"nada.json\")\nworld.loadScene(\"Cave.json\")\nworld.create(\"coin.json\")\n");
    const GameProblems more = checkGame(kGame);
    CHECK(mentions(more.errors, "scenes/outra.json: entities[0]") && mentions(more.errors, "objects/ruim.json: Light") && mentions(more.errors, "models/nada.glb"));
    CHECK(more.warnings.size() == 2 && mentions(more.warnings, "não existe objects/nada.json") && mentions(more.warnings, "\"Cave.json\" difere"));

    writeText(kGame / "scenes" / "main.json", "{");
    CHECK(!checkGame(kGame).errors.empty());
    CHECK(!checkGame(kFolder / "nada").errors.empty());
}

void icons() {
    ImageData red{{100, 100}, std::vector<std::byte>(40000)};
    for (size_t i = 0; i < 10000; ++i) { // metade de cima transparente e de outra cor: não pode manchar
        red.rgba[i * 4 + (i < 5000 ? 1 : 0)] = std::byte{255};
        red.rgba[i * 4 + 3] = std::byte{i < 5000 ? uint8_t{0} : uint8_t{255}};
    }
    const std::vector<IconImage> images = iconImages(red);
    CHECK(images.size() == 6 && images[0].size == 256 && images[5].size == 16);
    CHECK(images[5].data.size() == 40 + 16 * 16 * 4 + 16 * 4);
    const std::byte* bottom = &images[5].data[40]; // a primeira linha é a de baixo, em BGRA
    CHECK(bottom[0] == std::byte{0} && bottom[1] == std::byte{0} && bottom[2] == std::byte{255} && bottom[3] == std::byte{255});
    const std::byte* top = &images[5].data[40 + 15 * 16 * 4];
    CHECK(top[3] == std::byte{0});

    std::vector<std::byte> other(100); // um programa do Linux fica igual
    hideConsole(other);
    CHECK(other == std::vector<std::byte>(100));
    std::vector<std::byte> cut = fakeProgram(3);
    cut.resize(0x90);
    hideConsole(cut);
    CHECK(cut.size() == 0x90);
}

} // namespace

int main() {
    exporting();
    checking();
    icons();
    fs::remove_all(kFolder);
    return testResult();
}
