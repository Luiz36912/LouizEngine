#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {

struct GuiScope;

// Texto com valores no meio: "Moedas: {coins}". "{time.minutes}" entra em uma tabela e
// "{{" escreve uma chave. Um nome sem valor vira texto vazio.
// "{on|true=Sim|false=Não}" troca o valor por um texto; o último, sem "=", serve para qualquer outro valor.
class GuiTemplate {
public:
    GuiTemplate() = default;
    explicit GuiTemplate(std::string_view text); // lança std::runtime_error se faltar uma chave

    bool empty() const { return pieces_.empty(); }
    std::string expand(const GuiScope& scope) const;

private:
    struct Piece {
        std::string text;
        bool name = false;
        std::vector<std::pair<std::string, std::string>> choices; // de cada valor, o texto
        std::optional<std::string> otherwise;
    };
    std::vector<Piece> pieces_;
};

// "{alive}" ou "!{alive}". Falso se o texto der vazio, "0" ou "false".
class GuiCondition {
public:
    GuiCondition() = default; // sempre verdadeira
    explicit GuiCondition(std::string_view text);
    bool test(const GuiScope& scope) const;

private:
    GuiTemplate text_;
    bool always_ = true;
    bool inverted_ = false;
};

} // namespace eng
