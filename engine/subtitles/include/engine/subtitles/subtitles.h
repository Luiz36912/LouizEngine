#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace eng {

struct Subtitle {
    double start = 0; // em segundos
    double end = 0;
    std::string text; // pode ter várias linhas
};

// Lê um arquivo SRT, em UTF-8. As marcas de estilo, como <i>, são ignoradas. Lança std::runtime_error dizendo a linha
// do problema.
std::vector<Subtitle> parseSubtitles(std::string_view text);

} // namespace eng
