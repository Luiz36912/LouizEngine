#include <engine/subtitles/library.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <exception>

namespace eng {

void SubtitleLibrary::setLanguage(std::string language) {
    const bool valid = (language.size() == 2 || language.size() == 3) && std::ranges::all_of(language, [](char c) { return c >= 'a' && c <= 'z'; });
    if (!valid) language.clear();
    if (language == language_) return;
    language_ = std::move(language);
    loaded_.clear();
}

const std::vector<Subtitle>* SubtitleLibrary::of(std::string_view asset) {
    auto found = loaded_.find(asset);
    if (found == loaded_.end()) {
        found = loaded_.emplace(std::string(asset), std::vector<Subtitle>{}).first;
        const std::string base(asset.substr(0, asset.rfind('.')));
        try {
            std::filesystem::path file = resolveInside(assetDir_, base + "." + language_ + ".srt");
            if (language_.empty() || !std::filesystem::exists(file)) file = resolveInside(assetDir_, base + ".srt");
            if (std::filesystem::exists(file)) found->second = parseSubtitles(readTextFile(file));
        } catch (const std::exception& error) {
            log::error("Legendas de \"{}\": {}", asset, error.what());
        }
    }
    return found->second.empty() ? nullptr : &found->second;
}

} // namespace eng
