#include <engine/core/cli.h>
#include <engine/core/file.h>
#include <engine/core/log.h>
#include <engine/platform/filesystem.h>
#include <exporter/exporter.h>

#include <cstdio>
#include <exception>
#include <filesystem>

using namespace eng;

namespace {

constexpr const char* kHelp = R"(Uso: exporter [opções]
Monta uma pasta com o jogo pronto para distribuir.
  --game PASTA       jogo (padrão games/demo)
  --out PASTA        onde criar a pasta do jogo (padrão export)
  --server           inclui o servidor dedicado
  --check            só confere o jogo
  --programs PASTA   client e server de outra compilação, como a do Linux)";

int run(cli::Args args) {
    if (cli::hasFlag(args, "--help")) {
        std::puts(kHelp);
        return 0;
    }
    const auto folder = [&](const char* name, const char* standard) {
        return std::filesystem::absolute(fromUtf8(cli::text(args, name).value_or(standard)));
    };
    const std::filesystem::path game = folder("--game", "games/demo");
    if (cli::hasFlag(args, "--check")) {
        const GameProblems problems = checkGame(game);
        for (const std::string& error : problems.errors) log::error("{}", error);
        for (const std::string& warning : problems.warnings) log::warn("{}", warning);
        if (problems.errors.empty()) log::info("Nenhum erro");
        return problems.errors.empty() ? 0 : 1;
    }
    ExportOptions options{.game = game, .output = folder("--out", "export"), .server = cli::hasFlag(args, "--server")};
    if (const auto programs = cli::text(args, "--programs")) options.programs = std::filesystem::absolute(fromUtf8(*programs));
    const ExportResult result = exportGame(options);
    for (const std::string& warning : result.warnings) log::warn("{}", warning);
    log::info("Pronto: {} ({} arquivos, {:.1f} MB)", toUtf8(result.program), result.files,
              static_cast<double>(result.bytes) / (1 << 20));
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
