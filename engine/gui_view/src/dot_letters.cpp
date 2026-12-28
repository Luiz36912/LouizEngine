#include "dot_letters.h"

#include <engine/core/file.h>
#include <engine/gui/dot_font.h>
#include <engine/platform/image.h>

#include <imgui_internal.h> // quem desenha as letras no lugar do padrão

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace eng {
namespace {

struct Letters {
    DotFont font;
    ImageData sheet;
};

const Letters& lettersOf(const ImFontConfig* source) { return *static_cast<const Letters*>(source->FontLoaderData); }

bool begin(ImFontAtlas*, ImFontConfig* source) {
    source->FontLoaderData = source->FontData;
    source->FontData = nullptr;
    source->FontDataSize = 0;
    return true;
}

void end(ImFontAtlas*, ImFontConfig* source) {
    delete static_cast<Letters*>(source->FontLoaderData);
    source->FontLoaderData = nullptr;
}

int numberOf(ImFontAtlas*, ImFontConfig* source, ImWchar letter) { return lettersOf(source).font.find(letter) + 1; } // 0: não tem

bool contains(ImFontAtlas*, ImFontConfig* source, int number) {
    return number > 0 && number <= static_cast<int>(lettersOf(source).font.letters.size());
}

bool measureLine(ImFontAtlas*, ImFontConfig* source, ImFontBaked* baked, void*) {
    if (!source->MergeMode) baked->Ascent = baked->Size; // o quadro é a linha inteira
    return true;
}

bool draw(ImFontAtlas* atlas, ImFontConfig* source, ImFontBaked* baked, void*, int number, ImFontGlyph* glyph, float* onlyAdvance) {
    const Letters& letters = lettersOf(source);
    const float density = source->RasterizerDensity * baked->RasterizerDensity, line = baked->Size * density;
    const float scale = dotScale(letters.font, line);
    const auto pixels = [&](uint32_t dots) { return static_cast<uint32_t>(std::max(std::lround(static_cast<float>(dots) * scale), 1L)); };
    const float advance = static_cast<float>(pixels(letters.font.advance)) / density;
    if (onlyAdvance) {
        *onlyAdvance = advance;
        return true;
    }
    glyph->AdvanceX = advance;
    const Extent2D size{pixels(letters.font.width), pixels(letters.font.height)};
    const ImageData drawn = drawDots(letters.font, letters.sheet, static_cast<uint32_t>(number - 1), size);
    if (std::ranges::all_of(drawn.rgba, [](std::byte value) { return value == std::byte{0}; })) return true; // um espaço

    const ImFontAtlasRectId place = ImFontAtlasPackAddRect(atlas, static_cast<int>(size.width), static_cast<int>(size.height));
    if (place == ImFontAtlasRectId_Invalid) return false;
    const float top = std::round((line - static_cast<float>(size.height)) / 2);
    glyph->X0 = 0;
    glyph->Y0 = top / density;
    glyph->X1 = static_cast<float>(size.width) / density;
    glyph->Y1 = (top + static_cast<float>(size.height)) / density;
    glyph->Visible = true;
    glyph->PackId = place;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, source, glyph, ImFontAtlasPackGetRect(atlas, place),
                                       reinterpret_cast<const unsigned char*>(drawn.rgba.data()), ImTextureFormat_RGBA32,
                                       static_cast<int>(size.width * 4));
    return true;
}

const ImFontLoader* loader() {
    static const ImFontLoader made = [] {
        ImFontLoader one;
        one.Name = "pontos";
        one.FontSrcInit = begin;
        one.FontSrcDestroy = end;
        one.FontSrcGetGlyphIndexFromCodepoint = numberOf;
        one.FontSrcContainsGlyph = contains;
        one.FontBakedInit = measureLine;
        one.FontBakedLoadGlyph = draw;
        return one;
    }();
    return &made;
}

} // namespace

ImFont* addDotLetters(const std::filesystem::path& assetDir, const std::filesystem::path& file) {
    auto letters = std::make_unique<Letters>();
    letters->font = parseDotFont(readTextFile(file));
    letters->sheet = decodeImage(readFile(resolveInside(assetDir, letters->font.image)));
    ImFontConfig config;
    config.FontLoader = loader();
    config.FontData = letters.get();
    config.FontDataSize = sizeof(Letters);
    config.FontDataOwnedByAtlas = false;
    ImFont* added = ImGui::GetIO().Fonts->AddFont(&config);
    if (!added) throw std::runtime_error("a fonte não pôde ser usada");
    letters.release(); // agora é da fonte
    return added;
}

} // namespace eng
