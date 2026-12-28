#include <engine/core/cli.h>
#include <engine/core/file.h>
#include <engine/core/log.h>
#include <session/host.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <thread>

using namespace eng;

namespace {

constexpr const char* kHelp = R"(Uso: server [opções]
  --port N           porta da partida (padrão 27600, UDP)
  --players N        limite de jogadores (padrão: maxPlayers de game.json, ou 16)
  --password TEXTO   só entra quem souber a senha
  --per-address N    limite de jogadores por endereço de internet (padrão 8)
  --game PASTA       pasta do jogo (padrão games/demo, ao lado do programa)
  --saves PASTA      onde ficam o progresso, a chave do servidor e a lista de banidos
                     (padrão saves, ao lado do programa)
  --no-save          não lê nem grava progresso
  --this-computer    só aceita jogadores deste computador
  --hidden           não aparece na busca da rede local
  --ticks N          encerra após N passos)";

std::atomic<bool> g_stop{false};
static_assert(std::atomic<bool>::is_always_lock_free); // exigido em tratador de sinal

int run(cli::Args args) {
    if (cli::hasFlag(args, "--help")) {
        std::puts(kHelp);
        return 0;
    }
    using Clock = std::chrono::steady_clock;
    const uint64_t maxTicks = cli::number(args, "--ticks").value_or(0);
    const uint64_t port = cli::number(args, "--port").value_or(kGamePort);
    if (port > UINT16_MAX) throw std::invalid_argument("--port deve ir até 65535");
    const auto gameDir = cli::text(args, "--game");
    const std::filesystem::path own = std::filesystem::path(args[0]).parent_path();
    const bool exported = std::filesystem::exists(own / "game" / "game.json"); // servidor de um jogo exportado
    const Game game = loadGame(gameDir ? fromUtf8(*gameDir) : exported ? own / "game" : own / "games" / "demo");

    HostConfig config;
    config.online = true;
    config.maxPlayers = std::clamp<uint64_t>(cli::number(args, "--players").value_or(game.maxPlayers), 1, 1000);
    config.address = {cli::hasFlag(args, "--this-computer") ? net::kLocalIp : net::kAnyIp, static_cast<uint16_t>(port)};
    config.maxPerAddress = std::max<uint64_t>(cli::number(args, "--per-address").value_or(config.maxPerAddress), 1);
    if (const auto password = cli::text(args, "--password")) config.password = *password;
    if (!cli::hasFlag(args, "--no-save")) {
        const auto saves = cli::text(args, "--saves");
        config.saves = saves ? fromUtf8(*saves) : own / "saves" / game.id;
    }
    if (cli::hasFlag(args, "--hidden")) config.discoveryPort = 0;

    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    Host host(game, config);
    log::info("{}: servidor a {} passos/s (Ctrl+C encerra)", game.name, kTickRate);

    const auto start = Clock::now();
    const auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    while (!g_stop && (maxTicks == 0 || host.session().tick() < maxTicks)) {
        host.update(elapsed());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    log::info("{} passos em {:.2f} s", host.session().tick(), elapsed());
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
