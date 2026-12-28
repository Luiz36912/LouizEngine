#include <exporter/exporter.h>

#include "files.h"
#include "program.h"

#include <engine/core/file.h>
#include <engine/platform/filesystem.h>
#include <engine/platform/image.h>
#include <session/game.h>

#include <format>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace eng {
namespace {

namespace fs = std::filesystem;

constexpr const char* kMarker = "export.json"; // a pasta foi feita por aqui

// "client.exe" ou "client", conforme o sistema em que foi compilado.
std::optional<fs::path> findProgram(const fs::path& folder, const std::string& name) {
    for (const char* suffix : {".exe", ""})
        if (const fs::path file = folder / (name + suffix); fs::is_regular_file(file)) return file;
    return std::nullopt;
}

// O nome do jogo sem o que os sistemas não aceitam em arquivos.
std::string fileName(std::string_view name) {
    std::string result;
    for (const char c : name)
        if (static_cast<unsigned char>(c) >= 32 && std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos) result += c;
    while (!result.empty() && (result.back() == ' ' || result.back() == '.')) result.pop_back();
    while (!result.empty() && (result.front() == ' ' || result.front() == '.')) result.erase(0, 1);
    return result.empty() ? "Jogo" : result;
}

void writeProgram(const fs::path& file, const std::vector<std::byte>& data) {
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) throw std::runtime_error(std::format("não foi possível gravar {}; se o jogo exportado estiver aberto, feche-o",
                                                   toUtf8(file)));
    fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add);
}

void copyFile(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}

// O client com o nome e o ícone do jogo.
fs::path placeProgram(const fs::path& client, const fs::path& folder, const std::string& name, const fs::path& icon, std::vector<std::string>& warnings) {
    const fs::path program = folder / fromUtf8(name + toUtf8(client.extension()));
    std::vector<std::byte> data = readFile(client);
    hideConsole(data);
    writeProgram(program, data);
    if (fs::exists(icon) && client.extension() == ".exe" && !setProgramIcon(program, iconImages(decodePng(readFile(icon)))))
        warnings.emplace_back("o programa ficou sem ícone: isso só funciona ao exportar no Windows");
    return program;
}

// O que o client precisa ter ao lado.
void placeEngineFiles(const fs::path& programs, const fs::path& folder) {
    for (const char* part : {"shaders", "fonts"})
        for (const std::string& file : filesOf(programs, part)) copyFile(programs / fromUtf8(file), folder / fromUtf8(file));
    copyFile(programs / "licenses.txt", folder / "licenses.txt");
}

} // namespace

fs::path addProgram(const fs::path& folder, std::vector<std::string>& warnings) {
    const fs::path root = fs::exists(folder / "game.json") ? folder : folder / "game";
    const Game game = loadGame(root);
    const fs::path programs = releasePrograms();
    const fs::path program = placeProgram(*findProgram(programs, "client"), folder, fileName(game.name), root / "icon.png", warnings);
    placeEngineFiles(programs, folder);
    return program;
}

fs::path releasePrograms() {
    const fs::path own = executableDir();
    const fs::path release = (own / ".." / ".." / "release" / "bin").lexically_normal(); // vizinha, em build/
    if (findProgram(release, "client")) return release;
#ifdef NDEBUG
    if (findProgram(own, "client")) return own;
#endif
    throw std::runtime_error("compile a versão otimizada antes de exportar: scripts/build com \"release\"");
}

ExportResult exportGame(const ExportOptions& options) {
    ExportResult result;
    GameProblems problems = checkGame(options.game);
    if (!problems.errors.empty()) {
        std::string text = "O jogo tem erros:";
        for (const std::string& error : problems.errors) text += "\n- " + error;
        throw std::runtime_error(text);
    }
    result.warnings = std::move(problems.warnings);

    const Game game = loadGame(options.game);
    const fs::path programs = options.programs.empty() ? releasePrograms() : options.programs;
    const auto client = findProgram(programs, "client");
    const auto server = findProgram(programs, "server");
    if (!client || (options.server && !server))
        throw std::runtime_error(std::format("{} não está em {}", client ? "server" : "client", toUtf8(programs)));

    const std::string name = fileName(game.name);
    result.folder = options.output / fromUtf8(name);
    const fs::path source = fs::weakly_canonical(options.game);
    const fs::path relative = fs::weakly_canonical(result.folder).lexically_relative(source);
    if (!relative.empty() && *relative.begin() != "..") throw std::runtime_error("exporte para fora da pasta do jogo");
    if (fs::exists(result.folder) && !fs::is_empty(result.folder) && !fs::exists(result.folder / kMarker))
        throw std::runtime_error(std::format("a pasta {} já existe e não é de uma exportação", toUtf8(result.folder)));
    fs::create_directories(result.folder);
    writeTextFile(result.folder / kMarker, std::format("{{\"game\": \"{}\"}}\n", game.id));

    // Primeiro os programas: se um estiver aberto, falha antes de mexer no resto.
    result.program = placeProgram(*client, result.folder, name, options.game / "icon.png", result.warnings);
    if (options.server)
        writeProgram(result.folder / fromUtf8(name + " Servidor" + toUtf8(server->extension())), readFile(*server));

    for (const char* folder : {"game", "shaders", "fonts"}) fs::remove_all(result.folder / folder);
    placeEngineFiles(programs, result.folder);

    const fs::path target = result.folder / "game";
    for (const char* file : {"game.json", "input.json", "icon.png"})
        if (fs::exists(options.game / file)) copyFile(options.game / file, target / file);
    for (const char* folder : kGameFolders) {
        for (const std::string& file : filesOf(options.game, folder)) {
            if (gameFile(fromUtf8(file))) copyFile(options.game / fromUtf8(file), target / fromUtf8(file));
            else result.warnings.push_back(std::format("{} ficou de fora: a engine não usa esse tipo de arquivo", file));
        }
    }
    for (const auto& entry : fs::recursive_directory_iterator(result.folder)) {
        if (!entry.is_regular_file()) continue;
        ++result.files;
        result.bytes += entry.file_size();
    }
    return result;
}

} // namespace eng
