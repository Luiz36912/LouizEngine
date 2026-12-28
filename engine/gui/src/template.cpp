#include <engine/gui/template.h>

#include <engine/gui/state.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

std::string display(const Json& value) {
    switch (value.type()) {
    case Json::Type::Bool: return value.boolean() ? "true" : "false";
    case Json::Type::String: return value.string();
    case Json::Type::Number: {
        std::string text = std::format("{:.2f}", value.number());
        text.erase(text.find_last_not_of('0') + 1); // sempre há um ponto
        if (text.ends_with('.')) text.pop_back();
        return text == "-0" ? "0" : text;
    }
    case Json::Type::Array: return std::format("{}", value.items().size()); // quantos itens tem
    default: return {};
    }
}

// O que vem entre as chaves depois do nome: "true=Sim|false=Não|outro".
template <class Piece>
void readChoices(Piece& piece, std::string_view choices) {
    while (true) {
        const size_t end = choices.find('|');
        const std::string_view one = choices.substr(0, end);
        if (const size_t equals = one.find('='); equals != std::string_view::npos) piece.choices.emplace_back(one.substr(0, equals), one.substr(equals + 1));
        else if (end == std::string_view::npos) piece.otherwise = one;
        else throw std::runtime_error(std::format("\"{}\": esperado valor=texto", one));
        if (end == std::string_view::npos) return;
        choices.remove_prefix(end + 1);
    }
}

} // namespace

GuiTemplate::GuiTemplate(std::string_view text) {
    std::string plain;
    const auto flush = [&] {
        if (!plain.empty()) pieces_.push_back({std::move(plain), false, {}, {}});
        plain.clear();
    };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '{') {
            plain += text[i];
        } else if (text.substr(i + 1).starts_with('{')) {
            plain += '{';
            ++i;
        } else {
            const size_t end = text.find('}', i);
            if (end == std::string_view::npos || end == i + 1)
                throw std::runtime_error(std::format("\"{}\": esperado um nome entre chaves", text));
            flush();
            const std::string_view inside = text.substr(i + 1, end - i - 1);
            const size_t name = inside.find('|');
            Piece& piece = pieces_.emplace_back(std::string(inside.substr(0, name)), true);
            if (name != std::string_view::npos) readChoices(piece, inside.substr(name + 1));
            i = end;
        }
    }
    flush();
}

std::string GuiTemplate::expand(const GuiScope& scope) const {
    std::string result;
    for (const Piece& piece : pieces_) {
        if (!piece.name) {
            result += piece.text;
            continue;
        }
        const Json* found = scope.find(piece.text);
        const std::string value = found ? display(*found) : std::string();
        const auto choice = std::ranges::find(piece.choices, value, &std::pair<std::string, std::string>::first);
        result += choice != piece.choices.end() ? choice->second : piece.otherwise.value_or(value);
    }
    return result;
}

GuiCondition::GuiCondition(std::string_view text)
    : text_(text.starts_with('!') ? text.substr(1) : text), always_(false), inverted_(text.starts_with('!')) {}

bool GuiCondition::test(const GuiScope& scope) const {
    if (always_) return true;
    const std::string text = text_.expand(scope);
    return (!text.empty() && text != "0" && text != "false") != inverted_;
}

} // namespace eng
