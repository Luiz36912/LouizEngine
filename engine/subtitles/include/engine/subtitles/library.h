#pragma once
#include <engine/subtitles/subtitles.h>

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {

// As legendas de sons e vídeos: um arquivo .srt ao lado de cada um. Para "falas/ana.wav" em português, vale
// "falas/ana.pt.srt" ou, sem ele, "falas/ana.srt".
class SubtitleLibrary {
public:
    explicit SubtitleLibrary(std::filesystem::path assetDir) : assetDir_(std::move(assetDir)) {}

    void setLanguage(std::string language); // duas ou três letras, como "pt"; outra coisa vale como vazio
    const std::string& language() const { return language_; }

    // Lê no primeiro uso. nullptr se não houver; com problema, avisa uma vez.
    const std::vector<Subtitle>* of(std::string_view asset);

private:
    std::filesystem::path assetDir_;
    std::string language_;
    std::map<std::string, std::vector<Subtitle>, std::less<>> loaded_; // por asset; vazia = não há
};

} // namespace eng
