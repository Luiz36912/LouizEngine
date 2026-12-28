#include "asset_list.h"

#include <engine/core/file.h>

#include <algorithm>
#include <system_error>

namespace eng {

void AssetList::refresh() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_) return;
    next_ = now + std::chrono::seconds(2);

    files_.clear();
    std::error_code error; // arquivos podem sumir durante a leitura
    for (std::filesystem::recursive_directory_iterator entry(root_, error), end; !error && entry != end;
         entry.increment(error)) {
        std::error_code ignored;
        if (entry->is_regular_file(ignored)) files_.push_back(toUtf8(entry->path().lexically_relative(root_)));
    }
    for (std::string& file : files_) std::ranges::replace(file, '\\', '/');
    std::ranges::sort(files_);
}

std::vector<std::string> AssetList::inFolder(std::string_view folder, std::string_view extensions) const {
    std::vector<std::string> result;
    const std::string prefix = std::string(folder) + "/";
    for (const std::string& file : files_) {
        const std::string extension = extensionOf(file);
        if (file.starts_with(prefix) && !extension.empty() && extensions.find(extension) != std::string_view::npos)
            result.push_back(file.substr(prefix.size()));
    }
    return result;
}

std::string extensionOf(std::string_view file) {
    const size_t dot = file.find_last_of("./");
    if (dot == std::string_view::npos || file[dot] != '.') return {};
    std::string result(file.substr(dot));
    for (char& c : result)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return result;
}

} // namespace eng
