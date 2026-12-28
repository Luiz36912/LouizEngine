#include <exporter/exporter.h>

#include "files.h"

#include <engine/core/file.h>
#include <engine/platform/image.h>
#include <engine/scene/scene.h>
#include <engine/script/scripts.h>
#include <engine/streaming/parts.h>
#include <engine/subtitles/subtitles.h>
#include <engine/video/movie.h>
#include <session/game.h>
#include <session/server_session.h>

#include <cctype>
#include <format>
#include <set>
#include <stdexcept>
#include <string_view>

namespace eng {
namespace {

std::string lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// Nomes de arquivos entre aspas em text, como "sounds/coin.wav".
std::vector<std::string> mentions(std::string_view text) {
    constexpr std::string_view kTypes[]{".json", ".luau", ".glb", ".png", ".jpg", ".wav", ".mp3", ".flac", ".avi", ".ttf", ".otf", ".terrain", ".tiles"};
    std::vector<std::string> found;
    for (size_t start = text.find('"'); start != std::string_view::npos;) {
        const size_t end = text.find_first_of("\"\n", start + 1);
        if (end == std::string_view::npos) break;
        const std::string_view token = text.substr(start + 1, end - start - 1);
        for (const std::string_view type : kTypes)
            if (token.size() > type.size() && token.ends_with(type) && token.find('{') == std::string_view::npos)
                found.emplace_back(token);
        start = text[end] == '"' ? text.find('"', end + 1) : end; // depois do par; sem par, segue na outra linha
        if (start != std::string_view::npos && text[start] == '\n') start = text.find('"', start);
    }
    return found;
}

} // namespace

GameProblems checkGame(const std::filesystem::path& root) {
    GameProblems problems;
    std::set<std::string> files;
    std::set<std::string> anyCase;
    for (const char* folder : kGameFolders)
        for (std::string& file : filesOf(root, folder)) {
            anyCase.insert(lower(file));
            files.insert(std::move(file));
        }

    // O que falta em um .json faltaria sempre; em um script, a linha pode nem ser usada.
    const auto check = [&](const std::string& file, std::vector<std::string>& missing) {
        const std::string text = readTextFile(root / fromUtf8(file));
        const bool script = file.ends_with(".luau");
        for (const std::string& name : mentions(text)) {
            const bool json = name.ends_with(".json");
            if (json && !script) continue; // conferido ao abrir as cenas
            const bool object = !anyCase.contains(lower("scenes/" + name));
            const std::string path = (json ? object ? "objects/" : "scenes/" : name.ends_with(".luau") ? "scripts/" : "assets/") + name;
            if (files.contains(path)) continue;
            if (anyCase.contains(lower(path)))
                missing.push_back(std::format("{}: \"{}\" difere do nome do arquivo em maiúsculas, e no Linux não seria achado",
                                              file, name));
            else missing.push_back(std::format("{}: não existe {}", file, path));
        }
        if (!script) return;
        if (std::string error = scriptError(file, text); !error.empty()) problems.errors.push_back(std::move(error));
    };
    const auto attempt = [&](const std::string& file, const auto& action) {
        try {
            action();
        } catch (const std::exception& error) {
            problems.errors.push_back(std::format("{}: {}", file, error.what()));
        }
    };
    try {
        const Game game = loadGame(root);
        const ServerSession trial(game); // lê a primeira cena, as telas e os jogadores
        check("game.json", problems.errors);
        const Registry registry = createGameRegistry();
        for (const auto& [name, text] : game.scenes)
            attempt("scenes/" + name, [&] { PartFiles(game.scenes, game.objects).plan(loadScene(registry, text, game.objects)); });
        for (const std::string& name : game.objects.names())
            attempt("objects/" + name, [&] {
                World scratch;
                loadTree(registry, game.objects.original(name), scratch);
            });
    } catch (const std::exception& error) {
        problems.errors.emplace_back(error.what());
    }
    for (const std::string& file : files) {
        if (file.starts_with("scenes/") || file.starts_with("objects/") || file.starts_with("ui/") || file.ends_with(".tiles"))
            check(file, problems.errors);
        else if (file.starts_with("scripts/") && file.ends_with(".luau")) check(file, problems.warnings);
        else if (file.ends_with(".srt")) attempt(file, [&] { parseSubtitles(readTextFile(root / fromUtf8(file))); });
        else if (file.ends_with(".avi")) attempt(file, [&] { checkMovie(root / fromUtf8(file)); });
    }
    if (std::filesystem::exists(root / "icon.png")) {
        try {
            const ImageData icon = decodePng(readFile(root / "icon.png"));
            if (icon.size.width != icon.size.height) problems.errors.emplace_back("icon.png precisa ser quadrado");
        } catch (const std::runtime_error& error) {
            problems.errors.push_back(std::format("icon.png: {}", error.what()));
        }
    }
    return problems;
}

} // namespace eng
