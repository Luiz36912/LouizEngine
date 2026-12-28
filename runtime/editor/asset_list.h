#pragma once
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {

// Arquivos da pasta do jogo, relidos de tempos em tempos.
class AssetList {
public:
    explicit AssetList(std::filesystem::path root) : root_(std::move(root)) {}

    void refresh(); // uma vez por quadro; só relê o disco a cada poucos segundos
    void rescan() { next_ = {}; } // relê no próximo refresh()
    // Caminhos com "/", a partir da pasta do jogo: "assets/models/tree.glb".
    const std::vector<std::string>& files() const { return files_; }
    const std::filesystem::path& root() const { return root_; }

    // Os de uma pasta com uma das extensões (".glb.png"), sem o nome da pasta na frente.
    std::vector<std::string> inFolder(std::string_view folder, std::string_view extensions) const;

private:
    std::filesystem::path root_;
    std::vector<std::string> files_;
    std::chrono::steady_clock::time_point next_{};
};

std::string extensionOf(std::string_view file); // com ponto, em minúsculas; vazio se não houver

} // namespace eng
