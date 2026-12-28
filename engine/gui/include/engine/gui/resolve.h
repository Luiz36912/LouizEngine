#pragma once
#include <engine/gui/library.h>
#include <engine/gui/state.h>

#include <functional>
#include <string>
#include <vector>

namespace eng {

// Uma peça visível, com os valores já no lugar dos nomes. Peças com "items" viram várias.
struct GuiNode {
    const GuiElement* element = nullptr;
    std::string text;
    std::string image; // ou vídeo
    std::string quads; // GuiElement::quads
    std::string chosen; // imagem do botão escolhido
    std::string click; // ou, em um vídeo, o fim dele
    std::string left, right; // de botão: GuiElement::left e right
    std::string hint;  // do botão escolhido
    std::string start; // de campo: o texto com que ele começa
    bool focus = false; // GuiElement::focus
    Color8 color;
    Color8 textColor;
    Color8 background;
    float fraction = 0; // de barra e de controle deslizante, 0 a 1
    float least = 0, most = 1, now = 0; // de controle deslizante
    float rotation = 0; // de imagem, em graus
    GuiPoint position; // pedidos pela peça, já sem nomes de valores
    GuiPoint asked;    // tamanho; 0 = o do conteúdo

    GuiPoint at; // canto superior esquerdo, depois de arrangeGui()
    GuiPoint size;
    std::vector<GuiNode> children;
};

std::vector<GuiNode> resolveGui(const GuiScreen& screen, const GuiState& state);

// Tamanho do texto ou da imagem de uma peça; wrap é a largura para quebrar linhas, 0 = não quebra.
using GuiMeasure = std::function<GuiPoint(const GuiNode& node, float wrap)>;
void arrangeGui(std::vector<GuiNode>& nodes, GuiPoint area, const GuiMeasure& measure);

// Clique feito por alguém. O servidor só aceita o que está mesmo na tela da pessoa.
struct GuiClick {
    static constexpr uint16_t kBack = 0xFFFF; // GuiScreen::back

    std::string screen;
    uint16_t element = 0;
    std::string action;
    Json fields = Json::object(); // por GuiElement::name: texto dos campos da tela e número do controle deslizante que mudou
};
bool possibleClick(const GuiClick& click, const GuiLibrary& library, const GuiState& state);

} // namespace eng
