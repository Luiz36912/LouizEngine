#include "editor.h"

#include <engine/core/cli.h>
#include <engine/core/file.h>
#include <engine/core/log.h>
#include <engine/platform/filesystem.h>
#include <engine/rhi/vulkan/vulkan_device.h>
#include <engine/ui/ui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <thread>

using namespace eng;

namespace {

#ifdef NDEBUG
constexpr bool kDebugBuild = false;
#else
constexpr bool kDebugBuild = true;
#endif

constexpr const char* kHelp = R"(Uso: editor [opções]
  --game PASTA       jogo a editar (padrão games/demo)
  --play             já começa testando o jogo
  --mute             sem som ao testar
  --frames N         encerra após N quadros, sem salvar
  --no-vsync         não limita o FPS ao monitor
  --validation       liga a validação gráfica também em release)";

// A cópia ao lado do programa é refeita a cada compilação: só serve se não houver outra.
std::filesystem::path defaultGame() {
    const std::filesystem::path original = std::filesystem::current_path() / "games" / "demo";
    if (std::filesystem::exists(original / "game.json")) return original;
    return executableDir() / "games" / "demo";
}

int run(cli::Args args) {
    if (cli::hasFlag(args, "--help")) {
        std::puts(kHelp);
        return 0;
    }
    using Clock = std::chrono::steady_clock;
    const uint64_t maxFrames = cli::number(args, "--frames").value_or(0);
    const auto gameDir = cli::text(args, "--game");
    const std::filesystem::path root = gameDir ? std::filesystem::absolute(fromUtf8(*gameDir)) : defaultGame();

    Window window({.title = "Louiz Engine", .size = {1600, 900}});
    Extent2D size = window.size();
    const auto device = rhi::createVulkanDevice({
        .window = window.native(),
        .size = size,
        .vsync = !cli::hasFlag(args, "--no-vsync"),
        .validation = kDebugBuild || cli::hasFlag(args, "--validation"),
    });
    const std::filesystem::path layout = maxFrames ? std::filesystem::path() : executableDir() / "editor.ini";
    Ui ui(window, *device, executableDir(), layout);
    Editor editor(window, *device, root, !cli::hasFlag(args, "--mute"));

    uint64_t frames = 0;
    const Clock::time_point start = Clock::now();
    Clock::time_point last = start;
    while (!editor.finished() && (maxFrames == 0 || frames < maxFrames)) {
        window.pollEvents();
        const Clock::time_point now = Clock::now();
        const auto seconds = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;

        ui.begin();
        editor.update(seconds);
        ui.end();
        if (frames == 2 && !editor.playing() && cli::hasFlag(args, "--play")) editor.play();

        if (window.size().empty()) { // minimizada
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        if (window.size() != size) {
            size = window.size();
            device->resize(size);
        }
        if (rhi::CommandList* commands = device->beginFrame()) {
            editor.render(*commands);
            ui.draw(*commands, {});
            device->endFrame();
            ++frames;
        }
    }
    device->waitIdle();

    if (maxFrames) {
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        log::info("{} quadros em {:.2f} s ({:.0f} FPS)", frames, elapsed, static_cast<double>(frames) / elapsed);
    }
    if (const uint32_t errors = device->validationErrors()) {
        log::error("{} erro(s) de validação do Vulkan", errors);
        return 2;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run({argv, static_cast<size_t>(argc)});
    } catch (const std::exception& error) {
        log::error("{}", error.what());
        return 1;
    }
}
