#pragma once
#include <engine/gui/screen.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// As telas de um jogo: um arquivo .json por tela, na pasta ui/.
class GuiLibrary {
public:
    // Lança se algum arquivo tiver erro. Sem a pasta, não há telas.
    explicit GuiLibrary(std::filesystem::path folder);

    // Relê se algo mudou no disco; true se releu. Com erro, avisa e mantém as anteriores.
    bool refresh();

    const std::vector<GuiScreen>& screens() const { return screens_; } // de trás para a frente
    const GuiScreen* find(std::string_view name) const;

private:
    struct File {
        std::filesystem::path path;
        std::filesystem::file_time_type changed;
        bool operator==(const File&) const = default;
    };
    std::vector<File> list() const;
    static std::vector<GuiScreen> read(const std::vector<File>& files);

    std::filesystem::path folder_;
    std::vector<File> files_;
    std::vector<GuiScreen> screens_;
};

} // namespace eng
