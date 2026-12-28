#pragma once
#include <engine/core/file.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace eng {

// Tipos de arquivo que um jogo pode usar. Outros, como projetos do Blender, não são exportados.
inline bool gameFile(const std::filesystem::path& file) {
    static const std::vector<std::string> kTypes{".json", ".luau", ".glb", ".png", ".wav", ".mp3", ".flac", ".avi", ".srt", ".ttf", ".otf", ".terrain", ".tiles"};
    std::string type = toUtf8(file.extension());
    std::ranges::transform(type, type.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return std::ranges::find(kTypes, type) != kTypes.end();
}

// Arquivos de root/folder e subpastas, com o caminho a partir de root.
inline std::vector<std::string> filesOf(const std::filesystem::path& root, const std::string& folder) {
    std::vector<std::string> files = filesIn(root / folder);
    for (std::string& file : files) file.insert(0, folder + "/");
    return files;
}

inline constexpr const char* kGameFolders[]{"assets", "objects", "scenes", "scripts", "ui"};

} // namespace eng
