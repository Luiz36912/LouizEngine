#include <engine/gui/library.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace eng {

GuiLibrary::GuiLibrary(std::filesystem::path folder) : folder_(std::move(folder)), files_(list()), screens_(read(files_)) {}

std::vector<GuiLibrary::File> GuiLibrary::list() const {
    std::vector<File> result;
    std::error_code error; // um arquivo pode sumir durante a leitura
    for (std::filesystem::directory_iterator entry(folder_, error), end; !error && entry != end; entry.increment(error)) {
        if (entry->path().extension() != ".json") continue;
        std::error_code ignored;
        const auto changed = std::filesystem::last_write_time(entry->path(), ignored);
        if (!ignored) result.push_back({entry->path(), changed});
    }
    std::ranges::sort(result, {}, &File::path); // a ordem do sistema varia
    return result;
}

std::vector<GuiScreen> GuiLibrary::read(const std::vector<File>& files) {
    std::vector<GuiScreen> result;
    for (const File& file : files) {
        try {
            result.push_back(parseGuiScreen(toUtf8(file.path.stem()), readTextFile(file.path)));
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("{}: {}", toUtf8(file.path), error.what()));
        }
    }
    std::ranges::stable_sort(result, {}, &GuiScreen::order);
    return result;
}

bool GuiLibrary::refresh() {
    std::vector<File> files = list();
    if (files == files_) return false;
    files_ = std::move(files); // com erro, tenta de novo quando algo mudar
    try {
        screens_ = read(files_);
        return true;
    } catch (const std::runtime_error& error) {
        log::error("Telas não recarregadas: {}", error.what());
        return false;
    }
}

const GuiScreen* GuiLibrary::find(std::string_view name) const {
    const auto found = std::ranges::find(screens_, name, &GuiScreen::name);
    return found == screens_.end() ? nullptr : &*found;
}

} // namespace eng
