#include <engine/gui/screen.h>

#include <engine/core/json.h>
#include <engine/scene/fields.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace eng {
namespace {

using Type = GuiElement::Type;
using Layout = GuiElement::Layout;
using Align = GuiElement::Align;

constexpr size_t kMaxElements = 2000; // por tela

template <class T, size_t N>
T choose(const std::string& text, const std::array<std::pair<const char*, T>, N>& choices) {
    std::string names;
    for (const auto& [name, value] : choices) {
        if (text == name) return value;
        names += names.empty() ? name : std::string(", ") + name;
    }
    throw std::runtime_error(std::format("\"{}\" não serve; use {}", text, names));
}

constexpr std::array kTypes{std::pair{"panel", Type::Panel}, std::pair{"text", Type::Text},
                            std::pair{"image", Type::Image}, std::pair{"button", Type::Button},
                            std::pair{"bar", Type::Bar},     std::pair{"input", Type::Input},
                            std::pair{"video", Type::Video}, std::pair{"slider", Type::Slider},
                            std::pair{"quads", Type::Quads}};
constexpr std::array kLayouts{std::pair{"column", Layout::Column}, std::pair{"row", Layout::Row},
                              std::pair{"free", Layout::Free}};
constexpr std::array kAligns{std::pair{"start", Align::Start}, std::pair{"center", Align::Center},
                             std::pair{"end", Align::End}};
constexpr std::array kAnchors{
    std::pair{"topLeft", GuiPoint{0, 0}},    std::pair{"top", GuiPoint{0.5f, 0}},    std::pair{"topRight", GuiPoint{1, 0}},
    std::pair{"left", GuiPoint{0, 0.5f}},    std::pair{"center", GuiPoint{0.5f, 0.5f}}, std::pair{"right", GuiPoint{1, 0.5f}},
    std::pair{"bottomLeft", GuiPoint{0, 1}}, std::pair{"bottom", GuiPoint{0.5f, 1}}, std::pair{"bottomRight", GuiPoint{1, 1}}};
constexpr std::array kFills{std::pair{"width", std::pair{true, false}}, std::pair{"height", std::pair{false, true}},
                            std::pair{"both", std::pair{true, true}}};

float finite(const Json& json) {
    const float value = json.real();
    if (!std::isfinite(value)) throw std::runtime_error("número grande demais");
    return value;
}
void read(const Json& json, bool& value) { value = json.boolean(); }
void read(const Json& json, float& value) { value = finite(json); }
void read(const Json& json, int32_t& value) { value = json.integer(); }
void read(const Json& json, uint32_t& value) { value = json.unsignedInteger(); }
void read(const Json& json, std::string& value) { value = json.string(); }
void read(const Json& json, GuiPoint& value) {
    if (!json.isArray() || json.items().size() != 2) throw std::runtime_error("esperados 2 números");
    value = {finite(json.at(size_t{0})), finite(json.at(size_t{1}))};
}
void read(const Json& json, GuiTemplate& value) {
    value = json.type() == Json::Type::Number ? GuiTemplate(std::format("{}", json.number())) : GuiTemplate(json.string());
}
void read(const Json& json, GuiCondition& value) { value = GuiCondition(json.string()); }

// Cada número pode ser um valor: "position": ["{x}", 12].
void readPoint(const Json& json, GuiPoint& fixed, GuiTemplate& x, GuiTemplate& y) {
    if (!json.isArray() || json.items().size() != 2) throw std::runtime_error("esperados 2 números");
    const auto one = [](const Json& source, float& number, GuiTemplate& value) {
        if (source.type() == Json::Type::String) read(source, value);
        else read(source, number);
    };
    one(json.at(size_t{0}), fixed.x, x);
    one(json.at(size_t{1}), fixed.y, y);
}

// Lê os campos pedidos; o que sobrar no arquivo é erro, para um nome errado não passar.
class Reader {
public:
    explicit Reader(const Json& json) : json_(json) {
        if (!json.isObject()) throw std::runtime_error("esperado um objeto {...}");
    }

    template <class F>
    void with(const char* name, F&& use) {
        known_.emplace_back(name);
        const Json* source = json_.find(name);
        if (!source) return;
        try {
            use(*source);
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("{}: {}", name, error.what()));
        }
    }
    template <class T>
    void operator()(const char* name, T& value) {
        with(name, [&](const Json& source) { read(source, value); });
    }
    void color(const char* name, GuiTemplate& value) {
        with(name, [&](const Json& source) {
            if (source.string().find('{') == std::string::npos) parseGuiColor(source.string());
            read(source, value);
        });
    }
    void finish() const {
        for (const std::string& key : json_.keys())
            if (std::ranges::find(known_, key) == known_.end())
                throw std::runtime_error(std::format("campo desconhecido \"{}\"", key));
    }

private:
    const Json& json_;
    std::vector<std::string_view> known_;
};

// Aparência de partida: uma tela sem nenhuma cor escolhida já fica apresentável.
void setDefaults(GuiElement& element) {
    switch (element.type) {
    case Type::Panel: break;
    case Type::Text: element.color = GuiTemplate("#FFFFFF"); break;
    case Type::Image:
    case Type::Quads:
    case Type::Video: element.color = GuiTemplate("#FFFFFF"); break;
    case Type::Button:
        element.color = GuiTemplate("#2F6FDE");
        element.padding = {18, 9};
        element.radius = 8;
        element.align = Align::Center;
        break;
    case Type::Bar:
        element.color = GuiTemplate("#4BC16A");
        element.size = {200, 16};
        element.radius = 8;
        break;
    case Type::Input:
        element.value = GuiTemplate();
        element.color = GuiTemplate("#00000099");
        element.size = {260, 0};
        element.padding = {12, 9};
        element.radius = 8;
        break;
    case Type::Slider:
        element.color = GuiTemplate("#2F6FDE");
        element.size = {200, 24};
        element.padding = {4, 8};
        element.radius = 4;
        element.max = GuiTemplate("100");
        element.step = 5;
        break;
    }
}

std::vector<GuiElement> readElements(const Json& list, size_t& count);

GuiElement readElement(const Json& json, size_t& count) {
    if (count >= kMaxElements) throw std::runtime_error("peças demais em uma tela");
    GuiElement element;
    Reader read(json);
    element.id = static_cast<uint16_t>(count++);
    read.with("type", [&](const Json& source) { element.type = choose(source.string(), kTypes); });
    setDefaults(element);
    read("visible", element.visible);
    read("items", element.items);
    read.with("anchor", [&](const Json& source) { element.anchor = choose(source.string(), kAnchors); });
    read.with("position", [&](const Json& source) { readPoint(source, element.position, element.positionX, element.positionY); });
    read.with("size", [&](const Json& source) { readPoint(source, element.size, element.sizeX, element.sizeY); });
    read.with("fill", [&](const Json& source) {
        std::tie(element.fillWidth, element.fillHeight) = choose(source.string(), kFills);
    });
    read.with("padding", [&](const Json& source) {
        if (source.type() == Json::Type::Number) element.padding = {finite(source), finite(source)};
        else eng::read(source, element.padding);
    });
    read.with("align", [&](const Json& source) { element.align = choose(source.string(), kAligns); });
    read.color("color", element.color);
    read("radius", element.radius);

    const Type type = element.type;
    if (type == Type::Panel) {
        read.with("layout", [&](const Json& source) { element.layout = choose(source.string(), kLayouts); });
        read("gap", element.gap);
        read("clip", element.clip);
        read.with("children", [&](const Json& source) { element.children = readElements(source, count); });
    }
    if (type == Type::Text || type == Type::Button || type == Type::Input) {
        read("text", element.text);
        read("textSize", element.textSize);
        read("font", element.font);
        element.textSize = std::clamp(element.textSize, 4.0f, 300.0f);
    }
    if (type == Type::Text) read("shadow", element.shadow);
    if (type == Type::Button || type == Type::Input || type == Type::Slider) read.color("textColor", element.textColor);
    if (type == Type::Image) read("rotation", element.rotation);
    if (type == Type::Image || type == Type::Quads) read("smooth", element.smooth);
    if (type == Type::Quads) {
        read("quads", element.quads);
        read("units", element.units);
        read.with("images", [&](const Json& source) {
            if (!source.isArray()) throw std::runtime_error("esperada uma lista de imagens");
            if (source.items().size() > UINT16_MAX) throw std::runtime_error("imagens demais");
            for (const Json& image : source.items()) element.images.push_back(image.string());
        });
        if (!(element.units.x > 0 && element.units.y > 0)) throw std::runtime_error("units: maiores que 0");
    }
    if (type == Type::Image || type == Type::Button || type == Type::Slider) read("image", element.image);
    if (type == Type::Button || type == Type::Slider) {
        read("chosen", element.chosen);
        read("hint", element.hint);
        read.with("focus", [&](const Json& source) { element.focus.emplace(source.string()); });
    }
    if (type == Type::Button) {
        read("left", element.left);
        read("right", element.right);
    }
    if (type == Type::Video) {
        read("video", element.video);
        read("loop", element.loop);
        read("volume", element.volume);
        read("end", element.end);
    }
    if (type == Type::Bar || type == Type::Slider) {
        read("value", element.value);
        read("max", element.max);
        read.color("background", element.background);
    }
    if (type == Type::Slider) {
        read("min", element.min);
        read("step", element.step);
        read("name", element.name);
        if (element.name.empty()) throw std::runtime_error("um controle deslizante precisa de \"name\"");
        if (!(element.step > 0)) throw std::runtime_error("step: maior que 0");
    }
    if (type == Type::Button || type == Type::Input || type == Type::Slider) read("click", element.click); // de campo: ao apertar Enter
    if (type == Type::Input) {
        read("value", element.value);
        read("name", element.name);
        read("maxLength", element.maxLength);
        if (element.name.empty()) throw std::runtime_error("um campo precisa de \"name\"");
        if (element.maxLength < 1 || element.maxLength > 200) throw std::runtime_error("maxLength: use de 1 a 200");
    }
    read.finish();
    return element;
}

std::vector<GuiElement> readElements(const Json& list, size_t& count) {
    if (!list.isArray()) throw std::runtime_error("esperada uma lista [...]");
    std::vector<GuiElement> result;
    for (const Json& json : list.items()) {
        const size_t number = result.size() + 1;
        try {
            result.push_back(readElement(json, count));
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("peça {}: {}", number, error.what()));
        }
    }
    return result;
}

} // namespace

GuiScreen parseGuiScreen(std::string name, std::string_view text) {
    const Json json = Json::parse(text);
    GuiScreen screen;
    screen.name = std::move(name);
    Reader read(json);
    read("open", screen.open);
    read("modal", screen.modal);
    read("order", screen.order);
    read("back", screen.back);
    read("accept", screen.accept);
    read("wrap", screen.wrap);
    read("music", screen.music);
    if (!(screen.music >= 0 && screen.music <= 1)) throw std::runtime_error("music: de 0 a 1");
    read.with("keys", [&](const Json& source) {
        for (const std::string& action : source.keys()) screen.keys.emplace_back(action, GuiTemplate(source.at(action).string()));
    });
    read.with("sounds", [&](const Json& source) {
        Reader sounds(source);
        sounds("move", screen.moveSound);
        sounds("click", screen.clickSound);
        sounds("back", screen.backSound);
        sounds.finish();
    });
    size_t count = 0;
    read.with("elements", [&](const Json& source) { screen.elements = readElements(source, count); });
    read.finish();
    return screen;
}

bool showsList(const GuiScreen& screen, std::string_view list) {
    const auto search = [&](const auto& self, const std::vector<GuiElement>& elements) -> bool {
        return std::ranges::any_of(elements, [&](const GuiElement& element) { return element.items == list || self(self, element.children); });
    };
    return search(search, screen.elements);
}

Color8 parseGuiColor(const std::string& text) {
    if (text.empty()) return {0, 0, 0, 0};
    Color8 color;
    fields::fromJson(Json(text), color);
    return color;
}

} // namespace eng
