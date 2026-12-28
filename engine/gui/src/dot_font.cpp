#include <engine/gui/dot_font.h>

#include <engine/core/json.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace eng {
namespace {

uint32_t dots(const Json& value) {
    const uint32_t count = value.unsignedInteger();
    if (count < 1 || count > 256) throw std::runtime_error("os quadros têm de 1 a 256 pontos de lado");
    return count;
}

float valueOf(std::byte part) { return static_cast<float>(std::to_integer<int>(part)); }

std::vector<char32_t> decode(std::string_view text) {
    std::vector<char32_t> result;
    for (size_t at = 0; at < text.size();) {
        const auto first = static_cast<unsigned char>(text[at]);
        const size_t length = first < 0x80 ? 1 : first >> 5 == 6 ? 2 : first >> 4 == 14 ? 3 : first >> 3 == 30 ? 4 : 0;
        if (length == 0 || at + length > text.size()) throw std::runtime_error("\"letters\" não está em UTF-8");
        char32_t letter = length == 1 ? first : first & (0x7Fu >> length);
        for (size_t i = 1; i < length; ++i) letter = letter << 6 | (static_cast<unsigned char>(text[at + i]) & 0x3Fu);
        result.push_back(letter);
        at += length;
    }
    return result;
}

} // namespace

int DotFont::find(char32_t letter) const {
    const auto found = std::ranges::find(letters, letter);
    return found == letters.end() ? -1 : static_cast<int>(found - letters.begin());
}

DotFont parseDotFont(std::string_view json) {
    const Json data = Json::parse(json);
    DotFont font;
    font.image = data.at("image").string();
    font.width = dots(data.at("cell").at(size_t{0}));
    font.height = dots(data.at("cell").at(size_t{1}));
    const Json* advance = data.find("advance");
    font.advance = advance ? dots(*advance) : font.width;
    font.letters = decode(data.at("letters").string());
    if (font.letters.empty()) throw std::runtime_error("a fonte não tem letras");
    return font;
}

float dotScale(const DotFont& font, float line) {
    const float exact = line / static_cast<float>(font.height), whole = std::floor(exact + 0.1f);
    return whole >= 1 && exact - whole <= exact / 8 ? whole : exact;
}

ImageData drawDots(const DotFont& font, const ImageData& sheet, uint32_t letter, Extent2D size) {
    ImageData result{.size = size, .rgba = std::vector<std::byte>(size_t{size.width} * size.height * 4)};
    const uint32_t columns = std::max(sheet.size.width / font.width, 1u);
    const uint32_t left = letter % columns * font.width, top = letter / columns * font.height;
    if (left + font.width > sheet.size.width || top + font.height > sheet.size.height) return result; // a imagem acaba antes

    const float stepX = static_cast<float>(font.width) / static_cast<float>(size.width);
    const float stepY = static_cast<float>(font.height) / static_cast<float>(size.height);
    // Quanto do ponto fica dentro do pixel.
    const auto share = [](uint32_t dot, float from, float to) {
        return std::max(std::min(to, static_cast<float>(dot) + 1) - std::max(from, static_cast<float>(dot)), 0.0f);
    };
    const auto last = [](float to, uint32_t limit) { return std::min(static_cast<uint32_t>(std::ceil(to)), limit); };
    for (uint32_t y = 0; y < size.height; ++y) {
        const float y0 = static_cast<float>(y) * stepY, y1 = y0 + stepY;
        for (uint32_t x = 0; x < size.width; ++x) {
            const float x0 = static_cast<float>(x) * stepX, x1 = x0 + stepX;
            float sum[4]{}; // a cor já vezes a opacidade
            for (auto v = static_cast<uint32_t>(y0); v < last(y1, font.height); ++v)
                for (auto u = static_cast<uint32_t>(x0); u < last(x1, font.width); ++u) {
                    const std::byte* dot = &sheet.rgba[((size_t{top} + v) * sheet.size.width + left + u) * 4];
                    const float weight = share(u, x0, x1) * share(v, y0, y1) * valueOf(dot[3]);
                    for (int i = 0; i < 3; ++i) sum[i] += weight * valueOf(dot[i]);
                    sum[3] += weight;
                }
            if (sum[3] <= 0) continue;
            std::byte* pixel = &result.rgba[(size_t{y} * size.width + x) * 4];
            for (int i = 0; i < 3; ++i) pixel[i] = static_cast<std::byte>(std::lround(sum[i] / sum[3]));
            pixel[3] = static_cast<std::byte>(std::clamp(std::lround(sum[3] / (stepX * stepY)), 0L, 255L));
        }
    }
    return result;
}

} // namespace eng
