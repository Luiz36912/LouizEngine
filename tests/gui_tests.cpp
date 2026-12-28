#include "check.h"

#include <engine/core/base64.h>
#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/gui/dot_font.h>
#include <engine/gui/quads.h>
#include <engine/gui/resolve.h>
#include <engine/gui/store.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace eng;

namespace {

GuiState stateOf(const char* values) {
    Json changes = Json::object();
    changes.set("values", Json::parse(values));
    changes.set("screens", Json::object());
    GuiState state;
    state.apply(changes);
    return state;
}

template <class F>
std::string errorOf(F&& action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

void templates() {
    const GuiState state = stateOf(R"({"n": 3, "half": 0.5, "long": 1.23456, "minus": -0.001, "yes": true, "no": false,
        "zero": 0, "few": [4, 5], "none": [], "name": "Ana {n}", "time": {"minutes": 2, "deep": {"x": 7}}})");
    const GuiScope scope{&state, nullptr, {}, nullptr};
    const auto expand = [&](std::string_view text) { return GuiTemplate(text).expand(scope); };
    CHECK(expand("Moedas: {n}/{half}") == "Moedas: 3/0.5");
    CHECK(expand("{long} {minus}") == "1.23 0");
    CHECK(expand("{name}") == "Ana {n}"); // valores não são expandidos de novo
    CHECK(expand("{{n} {missing}{time.minutes}{time.deep.x}{time.nothing}{n.x}") == "{n} 27");
    CHECK(!errorOf([] { GuiTemplate("abc {n"); }).empty() && !errorOf([] { GuiTemplate("{}"); }).empty());

    GuiState own = state; // os nomes com "@" são só deste computador
    own.local.emplace("@subtitles", true);
    own.values.emplace("@language", "xx");
    CHECK(GuiTemplate("{@subtitles}{@language}").expand({&own, nullptr, {}, nullptr}) == "true");

    const auto test = [&](std::string_view text) { return GuiCondition(text).test(scope); };
    CHECK(test("{yes}") && test("{n}") && !test("{no}") && !test("{zero}") && !test("{missing}"));
    CHECK(!test("!{yes}") && test("!{missing}") && GuiCondition().test(scope));
    CHECK(expand("{few}{none}") == "20" && test("{few}") && test("!{none}")); // uma lista vale quantos itens tem
}

void parsing() {
    const auto error = [](const char* text) { return errorOf([&] { parseGuiScreen("x", text); }); };
    CHECK(error(R"({"elements": [{"type": "text", "text": "a"}, {"children": [{"colour": "#FFFFFF"}]}]})") ==
          "elements: peça 2: children: peça 1: campo desconhecido \"colour\"");
    CHECK(error(R"({"elements": [{"type": "txt"}]})").find("panel, text") != std::string::npos);
    CHECK(!error(R"({"elements": [{"color": "red"}]})").empty());
    CHECK(error(R"({"elements": [{"color": "{team}"}]})").empty());
    CHECK(!error(R"({"elements": [{"type": "input"}]})").empty()); // sem nome
    CHECK(!error(R"({"elements": [{"type": "text", "children": []}]})").empty());
    CHECK(!error("[]").empty());
}

void layout() {
    const GuiScreen screen = parseGuiScreen("x", R"({"elements": [
        {"anchor": "bottomRight", "position": [-10, -20], "size": [100, 50]},
        {"anchor": "center", "size": [300, 0], "padding": 10, "gap": 5, "align": "center", "children": [
            {"size": [50, 20]},
            {"type": "text", "text": "abcd", "fill": "width"},
            {"layout": "row", "fill": "width", "children": [
                {"size": [40, 10]}, {"fill": "both"}, {"fill": "width", "size": [0, 4]}]}]},
        {"fill": "both", "layout": "free", "children": [{"anchor": "right", "size": [20, 20]}]}]})");
    std::vector<GuiNode> nodes = resolveGui(screen, {});
    // Cada letra tem 10 x 20.
    arrangeGui(nodes, {1000, 720}, [](const GuiNode& node, float) {
        return GuiPoint{static_cast<float>(node.text.size()) * 10, 20};
    });
    const auto is = [](GuiPoint a, float x, float y) { return std::abs(a.x - x) < 0.01f && std::abs(a.y - y) < 0.01f; };
    CHECK(is(nodes[0].at, 890, 650) && is(nodes[0].size, 100, 50));
    const GuiNode& panel = nodes[1]; // 10 + 20 + 5 + 20 + 5 + 10 + 10
    CHECK(is(panel.size, 300, 80) && is(panel.at, 350, 320));
    CHECK(is(panel.children[0].at, 350 + 125, 330));
    CHECK(is(panel.children[1].at, 360, 355) && is(panel.children[1].size, 280, 20));
    const GuiNode& row = panel.children[2]; // sobram 280 - 40 - 2 * 8, para dois
    CHECK(is(row.children[1].size, 112, 10) && is(row.children[1].at, 408, 380));
    CHECK(is(row.children[2].size, 112, 4) && is(row.children[2].at, 528, 380));
    CHECK(is(nodes[2].children[0].at, 980, 350));

    // Lugar e giro vindos de valores; um que falte vale 0.
    const GuiState state = stateOf(R"({"x": -12.5, "turn": 450, "marks": [{"at": 7}, {"at": 9}]})");
    const GuiScreen moving = parseGuiScreen("x", R"({"elements": [{"position": ["{x}", 30], "size": [50, 50], "clip": true, "layout": "free", "children": [
        {"items": "marks", "type": "image", "image": "a.png", "position": ["{at}", "{missing}"], "size": [0, "{at}"], "rotation": "{turn}"}]}]})");
    std::vector<GuiNode> moved = resolveGui(moving, state);
    arrangeGui(moved, {1000, 720}, [](const GuiNode&, float) { return GuiPoint{4, 4}; });
    CHECK(is(moved[0].at, -12.5f, 30) && moved[0].element->clip);
    CHECK(is(moved[0].children[1].at, -3.5f, 30) && moved[0].children[1].rotation == 90);
    CHECK(is(moved[0].children[1].size, 9, 9)); // uma imagem mantém a proporção
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"position": [1]}]})"); }).empty());
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "text", "rotation": 5}]})"); }).empty());
    const GuiScreen dots = parseGuiScreen("x", R"({"elements": [{"type": "image", "image": "a.png"}, {"type": "image", "image": "a.png", "smooth": false}]})");
    CHECK(dots.elements[0].smooth && !dots.elements[1].smooth);
}

struct Folder {
    std::filesystem::path path = "gui_tests_files";
    Folder() {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~Folder() { std::filesystem::remove_all(path); }
};

void lists() {
    const GuiState state = stateOf(R"({"team": "Azul", "players": [
        {"name": "Ana", "coins": 5, "alive": true}, {"name": "Beto", "coins": 2, "alive": false}, {"name": "Caio", "alive": true}],
        "words": ["um", "dois"], "bad": 7, "life": 30, "color": "xyz"})");
    const GuiScreen screen = parseGuiScreen("x", R"({"elements": [
        {"items": "players", "visible": "{alive}", "children": [{"type": "text", "text": "{index} {name} {coins} {team}"}]},
        {"items": "words", "type": "text", "text": "{item}"},
        {"items": "bad", "type": "text", "text": "nunca"},
        {"type": "bar", "value": "{life}", "max": 120, "color": "{color}"}]})");
    const std::vector<GuiNode> nodes = resolveGui(screen, state);
    CHECK(nodes.size() == 5);
    CHECK(nodes[0].children[0].text == "1 Ana 5 Azul" && nodes[1].children[0].text == "3 Caio  Azul");
    CHECK(nodes[2].text == "um" && nodes[3].text == "dois");
    CHECK(showsList(screen, "words") && !showsList(screen, "goods"));
    const GuiScreen form = parseGuiScreen("x", R"({"elements": [{"children": [{"items": "words"}, {"type": "input", "name": "a", "value": "{team}!"}, {"type": "input", "name": "b"}]}]})");
    const std::vector<GuiNode> fields = resolveGui(form, state);
    CHECK(showsList(form, "words") && fields[0].children[2].start == "Azul!" && fields[0].children[3].start.empty());
    CHECK(std::abs(nodes[4].fraction - 0.25f) < 1e-5f && (nodes[4].color == Color8{255, 0, 255, 255}));
}

void store() {
    const Folder folder;
    writeTextFile(folder.path / "hud.json", R"({"open": true})");
    writeTextFile(folder.path / "shop.json", R"({"modal": true, "order": -1, "back": "close", "keys": {"run": "leave {score}"}, "elements": [
        {"items": "goods", "type": "button", "text": "{name}", "click": "buy {id}", "visible": "{stock}"}]})");
    GuiLibrary library(folder.path);
    CHECK(library.screens().size() == 2 && library.screens()[0].name == "shop");
    GuiStore store(library);
    GuiState seen; // o que a pessoa 1 recebe
    const auto receive = [&] {
        const Json changes = store.takeChanges(1);
        if (changes.type() == Json::Type::Null) return false;
        seen.apply(Json::parse(changes.dump()));
        return true;
    };

    store.set("score", 1);
    store.addPlayer(1);
    store.addPlayer(2);
    CHECK(receive() && seen.values.at("score") == Json(1)); // o que já existia
    CHECK(!receive());
    store.set("score", 1);
    CHECK(!receive()); // igual não é enviado
    store.set("score", 9, 1);
    store.set("score", 5);
    CHECK(receive() && seen.values.at("score") == Json(9)); // o da pessoa tem preferência
    store.set("score", {}, 1);
    CHECK(receive() && seen.values.at("score") == Json(5));
    store.set("score", {});
    CHECK(receive() && seen.values.empty());

    // Só vale clique no que está na tela.
    store.set("goods", Json::parse(R"([{"id": "sword", "stock": 1}, {"id": "bow", "stock": 0}])"));
    const auto possible = [&](const char* action, uint16_t element = 0) {
        return possibleClick({"shop", element, action}, library, store.view(1));
    };
    CHECK(!possible("buy sword"));
    store.show("shop", true, 1);
    CHECK(store.shown("shop", 1) && !store.shown("shop", 2) && !store.shown("shop") && store.shown("hud", 1));
    CHECK(possible("buy sword") && !possible("buy bow") && !possible("buy crown") && !possible("buy sword", 1));
    CHECK(possible("close", GuiClick::kBack) && !possible("buy sword", GuiClick::kBack));
    CHECK(library.find("shop")->keys.size() == 1 && library.find("shop")->keys[0].first == "run");
    CHECK(possible("leave ", GuiClick::kBack) && !possible("leave "));
    CHECK(receive() && seen.shown(*library.find("shop")));
    store.show("shop", false); // para todos
    CHECK(receive() && !seen.shown(*library.find("shop")) && !possible("buy sword"));

    CHECK(!errorOf([&] { store.show("nada", true); }).empty());
    CHECK(!errorOf([&] { store.set("x", std::string(20000, 'a')); }).empty());

    // Um vídeo avisa que terminou como se fosse um clique.
    const GuiScreen loud = parseGuiScreen("loud", R"({"modal": true, "sounds": {"move": "a.wav", "back": "b.wav"}})");
    CHECK(loud.moveSound == "a.wav" && loud.clickSound.empty() && loud.backSound == "b.wav");
    CHECK(!errorOf([] { parseGuiScreen("loud", R"({"sounds": {"open": "a.wav"}})"); }).empty());
    writeTextFile(folder.path / "film.json", R"({"open": true, "elements": [
        {"type": "video", "video": "videos/{film}.avi", "loop": true, "volume": 0.5, "end": "ended {film}"}, {"type": "video", "video": "a.avi"}]})");
    const GuiLibrary films(folder.path);
    store.set("film", "one");
    CHECK(possibleClick({"film", 0, "ended one"}, films, store.view(1)) && !possibleClick({"film", 0, "ended two"}, films, store.view(1)));
    CHECK(!possibleClick({"film", 1, ""}, films, store.view(1)));
    const std::vector<GuiNode> shown = resolveGui(*films.find("film"), store.view(1));
    CHECK(shown.size() == 2 && shown[0].image == "videos/one.avi" && shown[0].element->loop && shown[0].element->volume == 0.5f);
    std::filesystem::remove(folder.path / "film.json");

    // O botão que já vem escolhido, e o que ele diz enquanto é o escolhido.
    CHECK(loud.music == 1 && parseGuiScreen("x", R"({"music": 0.3})").music == 0.3f);
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"music": 2})"); }).empty());
    const GuiScreen pack = parseGuiScreen("pack", R"({"modal": true, "accept": "use", "wrap": true, "elements": [
        {"type": "button", "text": "a", "click": "a"},
        {"items": "goods", "type": "button", "text": "{name}", "click": "take {name}", "hint": "{name}, {index}", "focus": "{here}"}]})");
    CHECK(pack.accept == "use" && pack.wrap && !loud.wrap && loud.accept.empty());
    store.set("goods", Json::parse(R"([{"name": "faca"}, {"name": "erva", "here": true}])"), 1);
    const std::vector<GuiNode> things = resolveGui(pack, store.view(1));
    CHECK(things.size() == 3 && !things[0].focus && things[0].hint.empty() && !things[1].focus && things[2].focus && things[2].hint == "erva, 2");
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "text", "hint": "a"}]})"); }).empty()); // só de botão

    // Um texto para cada valor, e o que as setas para os lados fazem com uma escolha.
    writeTextFile(folder.path / "options.json", R"({"open": true, "elements": [
        {"type": "button", "text": "{level|low=Baixa|high=Alta} {on|true=Sim|false=Não} {level|x=1|}{level|x=1|?}", "left": "less", "right": "more {level}"},
        {"type": "slider", "name": "volume", "value": "{volume}", "min": 20, "click": "changed"},
        {"visible": "{tab|sound=1|}", "type": "text", "text": "som"}, {"visible": "{tab|image=1|}", "type": "text", "text": "imagem"}]})");
    const GuiLibrary options(folder.path);
    store.set("level", "low", 1);
    store.set("on", false, 1);
    store.set("volume", 70, 1);
    store.set("tab", "sound", 1);
    const auto resolved = [&] { return resolveGui(*options.find("options"), store.view(1)); };
    std::vector<GuiNode> choices = resolved();
    CHECK(choices.size() == 3 && choices[0].text == "Baixa Não ?" && choices[2].text == "som");
    CHECK(choices[0].left == "less" && choices[0].right == "more low" && choices[0].click.empty());
    CHECK(choices[1].least == 20 && choices[1].most == 100 && choices[1].now == 70 && std::abs(choices[1].fraction - 0.625f) < 1e-5f);
    CHECK(choices[1].element->step == 5 && choices[1].element->name == "volume");
    store.set("level", "medium", 1); // sem texto próprio: o valor mesmo
    store.set("volume", 900, 1);
    choices = resolved();
    CHECK(choices[0].text == "medium Não ?" && choices[1].now == 100 && choices[1].fraction == 1);
    const auto sends = [&](uint16_t element, const char* action) { return possibleClick({"options", element, action}, options, store.view(1)); };
    CHECK(sends(0, "less") && sends(0, "more medium") && !sends(0, "more low") && !sends(0, "changed") && !sends(0, "") && sends(1, "changed"));
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "slider"}]})"); }).empty()); // sem nome
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "slider", "name": "a", "step": 0}]})"); }).empty());
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "text", "text": "{a|b|c=d}"}]})"); }).empty());
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "text", "left": "a"}]})"); }).empty()); // só de botão
    std::filesystem::remove(folder.path / "options.json");

    store.removePlayer(1);
    CHECK(!errorOf([&] { store.set("x", 1, 1); }).empty());

    // Arquivo alterado: com erro, a tela antiga continua.
    CHECK(!library.refresh());
    writeTextFile(folder.path / "extra.json", "{");
    CHECK(!library.refresh() && library.screens().size() == 2);
    writeTextFile(folder.path / "extra.json", R"({"open": true })");
    std::filesystem::last_write_time(folder.path / "extra.json", std::filesystem::file_time_type::clock::now());
    CHECK(library.refresh() && library.screens().size() == 3);
}

// Uma peça de figuras: a lista vem em um valor, e cada uma tem quatro cantos, uma imagem e um jeito de se misturar.
void figures() {
    const GuiScreen screen = parseGuiScreen("x", R"({"elements": [{"type": "quads", "quads": "{list}", "images": ["a.png", "b.png"],
        "units": [160, 120], "size": [320, 0], "smooth": false, "color": "#FFFFFF80"}]})");
    const GuiElement& element = screen.elements[0];
    CHECK(element.images.size() == 2 && element.units.x == 160 && !element.smooth);
    ByteWriter out;
    for (int i = 0; i < 4; ++i) {
        out.u16(static_cast<uint16_t>(static_cast<int16_t>(i * 16 - 8))); // -0.5, 0.5, ...
        out.u16(static_cast<uint16_t>(i * 32));
        out.u16(static_cast<uint16_t>(i));
        out.u16(300);
        for (const int part : {1, 2, 3, 4}) out.u8(static_cast<uint8_t>(part * 10 + i));
    }
    out.u16(2);
    out.u8(2);
    out.u8(1);
    CHECK(out.size() == kGuiQuadBytes);
    GuiState state;
    state.values.emplace("list", toBase64(out.data()));
    std::vector<GuiNode> nodes = resolveGui(screen, state);
    arrangeGui(nodes, {1000, 720}, [](const GuiNode& node, float) { return node.element->units; });
    CHECK(nodes[0].size.x == 320 && nodes[0].size.y == 240 && nodes[0].color.a == 0x80); // com uma medida só, a outra acompanha
    const std::vector<GuiQuad> quads = readGuiQuads(nodes[0].quads);
    CHECK(quads.size() == 1 && quads[0].image == 2 && quads[0].blend == GuiQuad::Blend::Subtract && quads[0].bright);
    const GuiQuad::Corner& last = quads[0].corners[3];
    CHECK(quads[0].corners[0].at.x == -0.5f && last.at.x == 2.5f && last.at.y == 6 && last.image.x == 3 && last.image.y == 300);
    CHECK((last.color == Color8{13, 23, 33, 43}));
    CHECK(readGuiQuads("").empty());
    CHECK(!errorOf([] { readGuiQuads("AAAA"); }).empty() && !errorOf([] { readGuiQuads("não é"); }).empty());
    ByteWriter odd; // uma mistura que não existe
    for (size_t i = 0; i < kGuiQuadBytes; ++i) odd.u8(i == 50 ? 3 : 0);
    CHECK(!errorOf([&] { readGuiQuads(toBase64(odd.data())); }).empty());
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "quads", "units": [0, 1]}]})"); }).empty());
    CHECK(!errorOf([] { parseGuiScreen("x", R"({"elements": [{"type": "image", "quads": "{a}"}]})"); }).empty());

    const GuiLibrary none("nada");
    GuiStore store(none);
    store.addPlayer(1);
    store.setData("list", std::vector<std::byte>(1260 * kGuiQuadBytes));
    CHECK(readGuiQuads(store.view(1).values.at("list").string()).size() == 1260);
    CHECK(!errorOf([&] { store.setData("list", std::vector<std::byte>(kMaxGuiData + 1)); }).empty());
}

void dotFonts() {
    const DotFont font = parseDotFont(R"({"image": "a.png", "cell": [2, 2], "advance": 3, "letters": "aé "})");
    CHECK(font.image == "a.png" && font.advance == 3 && font.letters.size() == 3);
    CHECK(font.find(U'é') == 1 && font.find(U' ') == 2 && font.find(U'b') == -1);
    CHECK(parseDotFont(R"({"image": "a.png", "cell": [5, 2], "letters": "a"})").advance == 5);
    CHECK(!errorOf([] { parseDotFont(R"({"image": "a.png", "cell": [2, 2], "letters": ""})"); }).empty());
    CHECK(!errorOf([] { parseDotFont(R"({"image": "a.png", "cell": [0, 2], "letters": "a"})"); }).empty());

    // Um número inteiro de pixels por ponto, se ficar perto; senão, o tamanho pedido.
    CHECK(dotScale(font, 6) == 3 && dotScale(font, 6.3f) == 3 && dotScale(font, 5.9f) == 3 && dotScale(font, 9) == 4);
    CHECK(dotScale(font, 5) == 2.5f && dotScale(font, 1) == 0.5f);

    ImageData sheet{.size = {4, 4}, .rgba = std::vector<std::byte>(4 * 4 * 4)};
    const auto paint = [&](uint32_t x, uint32_t y, int r, int g, int b) {
        std::byte* dot = &sheet.rgba[(y * 4 + x) * 4];
        dot[0] = std::byte(r), dot[1] = std::byte(g), dot[2] = std::byte(b), dot[3] = std::byte{255};
    };
    paint(2, 0, 255, 255, 255); // a segunda letra: um ponto branco e um vermelho em cima, e nada embaixo
    paint(3, 0, 255, 0, 0);
    paint(0, 2, 0, 0, 255); // a terceira, na outra fileira
    const auto pixel = [](const ImageData& image, uint32_t x, uint32_t y) {
        const std::byte* at = &image.rgba[(y * image.size.width + x) * 4];
        std::vector<int> color;
        for (int i = 0; i < 4; ++i) color.push_back(std::to_integer<int>(at[i]));
        return color;
    };
    const std::vector<int> white{255, 255, 255, 255}, red{255, 0, 0, 255}, blue{0, 0, 255, 255};
    const ImageData twice = drawDots(font, sheet, 1, {4, 4});
    CHECK(pixel(twice, 0, 0) == white && pixel(twice, 1, 1) == white);
    CHECK(pixel(twice, 2, 0) == red && pixel(twice, 0, 2)[3] == 0);
    const ImageData third = drawDots(font, sheet, 2, {2, 2});
    CHECK(pixel(third, 0, 0) == blue);
    const std::vector<int> middle = pixel(drawDots(font, sheet, 1, {3, 2}), 1, 0); // metade de cada ponto
    CHECK(middle[0] == 255 && std::abs(middle[1] - 128) <= 1 && middle[3] == 255);
    const ImageData small = drawDots(font, sheet, 1, {1, 1});
    CHECK(std::abs(pixel(small, 0, 0)[3] - 128) <= 1); // o transparente só enfraquece
    const ImageData missing = drawDots(font, sheet, 7, {2, 2});
    CHECK(pixel(missing, 0, 0)[3] == 0); // a imagem acaba antes
}

} // namespace

int main() {
    dotFonts();
    figures();
    templates();
    parsing();
    layout();
    lists();
    store();
    return testResult();
}
