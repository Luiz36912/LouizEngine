#include <engine/platform/filesystem.h>

#include <engine/core/file.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_locale.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_stdinc.h>

#include <format>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace eng {

std::filesystem::path executableDir() {
    const char* path = SDL_GetBasePath(); // UTF-8 em todos os sistemas
    if (!path) throw std::runtime_error(std::string("SDL_GetBasePath falhou: ") + SDL_GetError());
    return fromUtf8(path);
}

std::filesystem::path userDataDir(const std::string& name) {
    const std::unique_ptr<char, decltype(&SDL_free)> path(SDL_GetPrefPath(nullptr, name.c_str()), SDL_free);
    if (!path) throw std::runtime_error(std::string("SDL_GetPrefPath falhou: ") + SDL_GetError());
    return fromUtf8(path.get());
}

std::string systemLanguage() {
    int count = 0;
    const std::unique_ptr<SDL_Locale*, decltype(&SDL_free)> locales(SDL_GetPreferredLocales(&count), SDL_free);
    return locales && count > 0 ? std::string(locales.get()[0]->language) : std::string();
}

void openExternally(const std::filesystem::path& file) {
    // Endereço file://, em que tudo que não é simples vira %XX.
    std::string url = "file://";
    const std::u8string path = std::filesystem::absolute(file).generic_u8string();
    if (!path.starts_with(u8'/')) url += '/'; // "C:/..."
    for (const char8_t c : path) {
        const auto byte = static_cast<unsigned char>(c);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                           (byte >= '0' && byte <= '9') || std::string_view("/:._-~").find(static_cast<char>(byte)) != std::string_view::npos;
        if (plain) url += static_cast<char>(byte);
        else url += std::format("%{:02X}", static_cast<unsigned>(byte));
    }
    if (!SDL_OpenURL(url.c_str())) throw std::runtime_error(std::format("{}: {}", toUtf8(file), SDL_GetError()));
}

} // namespace eng
