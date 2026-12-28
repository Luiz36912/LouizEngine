#include <engine/subtitles/subtitles.h>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace eng {
namespace {

std::string_view trimmed(std::string_view text) {
    const size_t first = text.find_first_not_of(" \t");
    return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// "01:02:03,450"; também com ponto e sem as horas. Tira de text o que leu.
std::optional<double> takeTime(std::string_view& text) {
    double total = 0;
    int parts = 0;
    while (true) {
        uint32_t value = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        if (parsed.ec != std::errc{} || ++parts > 3) return std::nullopt;
        text.remove_prefix(static_cast<size_t>(parsed.ptr - text.data()));
        total = total * 60 + value;
        if (!text.starts_with(':')) break;
        text.remove_prefix(1);
    }
    if (parts < 2) return std::nullopt;
    if (text.starts_with(',') || text.starts_with('.')) {
        text.remove_prefix(1);
        for (double unit = 0.1; !text.empty() && text[0] >= '0' && text[0] <= '9'; unit /= 10) {
            total += unit * (text[0] - '0');
            text.remove_prefix(1);
        }
    }
    return total;
}

std::string withoutStyle(std::string_view line) {
    std::string result;
    for (size_t i = 0; i < line.size(); ++i) {
        const std::string_view rest = line.substr(i);
        const bool letter = rest.size() > 1 && (rest[1] == '/' || (rest[1] >= 'a' && rest[1] <= 'z') || (rest[1] >= 'A' && rest[1] <= 'Z'));
        const char close = rest[0] == '<' && letter ? '>' : rest.starts_with("{\\") ? '}' : '\0';
        const size_t end = close == '\0' ? std::string_view::npos : rest.find(close);
        if (end == std::string_view::npos) result += line[i];
        else i += end;
    }
    return result;
}

} // namespace

std::vector<Subtitle> parseSubtitles(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::vector<Subtitle> result;
    bool inside = false; // depois da linha dos tempos, até uma linha vazia
    for (size_t number = 1; !text.empty(); ++number) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        line = trimmed(line);
        if (line.empty()) {
            inside = false;
        } else if (inside) {
            std::string& shown = result.back().text;
            if (!shown.empty()) shown += '\n';
            shown += withoutStyle(line);
        } else if (const size_t arrow = line.find("-->"); arrow != std::string_view::npos) {
            std::string_view from = line.substr(0, arrow), to = trimmed(line.substr(arrow + 3));
            const std::optional<double> start = takeTime(from), stop = takeTime(to);
            if (!start || !stop || !trimmed(from).empty()) throw std::runtime_error(std::format("linha {}: tempo inválido", number));
            if (*stop <= *start) throw std::runtime_error(std::format("linha {}: termina antes de começar", number));
            result.push_back({*start, *stop, {}});
            inside = true;
        } else if (line.find_first_not_of("0123456789") != std::string_view::npos) { // o número de cada legenda não faz falta
            throw std::runtime_error(std::format("linha {}: esperado um tempo, como 00:00:01,000 --> 00:00:03,000", number));
        }
    }
    std::erase_if(result, [](const Subtitle& subtitle) { return subtitle.text.empty(); });
    return result;
}

} // namespace eng
