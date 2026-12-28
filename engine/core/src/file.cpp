#include <engine/core/file.h>

#include <algorithm>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <string>

namespace eng {
namespace {

template <class Container>
Container readAll(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("não foi possível abrir " + toUtf8(path));
    const std::streamoff size = file.tellg();
    Container data;
    data.resize(static_cast<size_t>(std::max<std::streamoff>(size, 0)));
    file.seekg(0);
    if (size < 0 || !file.read(reinterpret_cast<char*>(data.data()), size))
        throw std::runtime_error("não foi possível ler " + toUtf8(path));
    return data;
}

} // namespace

std::vector<std::byte> readFile(const std::filesystem::path& path) { return readAll<std::vector<std::byte>>(path); }
std::string readTextFile(const std::filesystem::path& path) { return readAll<std::string>(path); }

void writeTextFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream file(path, std::ios::binary);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.close();
    if (!file) throw std::runtime_error("não foi possível gravar " + toUtf8(path));
}

std::string toUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path fromUtf8(std::string_view text) { return std::u8string(text.begin(), text.end()); }

std::vector<std::string> filesIn(const std::filesystem::path& folder, std::string_view extension) {
    std::vector<std::string> files;
    if (!std::filesystem::is_directory(folder)) return files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
        if (entry.is_regular_file() && (extension.empty() || entry.path().extension() == fromUtf8(extension)))
            files.push_back(toUtf8(entry.path().lexically_relative(folder)));
    std::ranges::sort(files);
    return files;
}

std::filesystem::path resolveInside(const std::filesystem::path& root, std::string_view name) {
    const std::filesystem::path relative = fromUtf8(name);
    // ':' e '\' só têm significado especial no Windows; recusá-los sempre mantém
    // o mesmo comportamento nos dois sistemas.
    const bool invalid = name.empty() || name.find_first_of(":\\") != std::string_view::npos ||
                         relative.has_root_path() || std::ranges::find(relative, "..") != relative.end();
    if (invalid) throw std::runtime_error("caminho inválido: " + std::string(name));
    return root / relative;
}

} // namespace eng
