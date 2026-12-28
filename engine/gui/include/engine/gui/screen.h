#pragma once
#include <engine/core/color.h>
#include <engine/gui/template.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {

// Medidas em pontos: a tela tem sempre 720 de altura, seja qual for a resolução.
struct GuiPoint {
    float x = 0;
    float y = 0;
};

// Peça de uma tela. Os campos e seus nomes no arquivo estão em docs/interface.md.
struct GuiElement {
    enum class Type : uint8_t { Panel, Text, Image, Button, Bar, Input, Video, Slider, Quads };
    enum class Layout : uint8_t { Column, Row, Free };
    enum class Align : uint8_t { Start, Center, End };

    Type type = Type::Panel;
    uint16_t id = 0; // ordem no arquivo; igual no servidor e nos clientes
    GuiCondition visible;
    std::string items; // lista cujos itens repetem esta peça; vazio = uma vez

    // Lugar
    GuiPoint anchor;   // 0 a 1: ponto do espaço em volta em que a peça se prende
    GuiPoint position; // a partir dele, para a direita e para baixo
    GuiPoint size;     // 0 = o do conteúdo
    GuiTemplate positionX, positionY, sizeX, sizeY; // os que não forem vazios valem no lugar dos números acima
    bool fillWidth = false;
    bool fillHeight = false;
    GuiPoint padding;

    // Conteúdo
    Layout layout = Layout::Column;
    Align align = Align::Start; // dos filhos no outro eixo, ou do texto
    float gap = 8;
    bool clip = false; // painel: esconde o que passar da borda
    GuiTemplate text; // de botão e texto; dica de um campo
    GuiTemplate image; // PNG ou JPEG da pasta assets; em botão, por cima da cor e atrás do texto
    GuiTemplate chosen; // de botão: a imagem enquanto ele é o escolhido; vazio = a mesma
    GuiTemplate rotation; // da imagem, em graus, no sentido do relógio; vazio = reta
    bool smooth = true;   // da imagem e das figuras: falso mostra os pontos dela inteiros, sem misturar os vizinhos ao ampliar
    GuiTemplate quads; // de figuras: a lista delas, como em quads.h
    std::vector<std::string> images; // as imagens que elas usam
    GuiPoint units{320, 240}; // o tamanho da peça nas medidas delas
    GuiTemplate video; // AVI da pasta assets
    bool loop = false;
    float volume = 1;
    GuiTemplate end; // o que onClick recebe quando o vídeo termina
    GuiTemplate value{"1"}; // de barra: 0 a max; de controle deslizante: min a max; de campo: o texto com que ele começa
    GuiTemplate max{"1"};
    GuiTemplate min{"0"};
    float step = 1; // do controle deslizante
    GuiTemplate click; // o que onClick recebe; "@quit" sai do jogo
    GuiTemplate left, right; // de botão: o que as setas para os lados enviam com ele escolhido, em vez de passar a outro
    GuiTemplate hint;  // de botão: enquanto ele é o escolhido, vale como {@hint} em todas as telas
    std::optional<GuiCondition> focus; // de botão: já vem escolhido quando a tela chega à frente, no lugar do primeiro
    std::string name;  // de campo e de controle deslizante: chave no terceiro argumento de onClick
    uint32_t maxLength = 32;

    // Aparência. Cores aceitam valores: "color": "{teamColor}".
    GuiTemplate color;
    GuiTemplate textColor{"#FFFFFF"};
    GuiTemplate background{"#00000099"}; // atrás da barra
    float textSize = 20;
    float radius = 0;
    bool shadow = false; // atrás do texto, para ler sobre a cena
    std::string font;    // TTF ou OTF da pasta assets; vazio = a da engine

    std::vector<GuiElement> children;
};

struct GuiScreen {
    std::string name; // do arquivo, sem .json
    bool open = false;  // aparece desde o começo
    bool modal = false; // solta o mouse e pausa os comandos do personagem
    int32_t order = 0;  // maior fica na frente
    std::string moveSound;  // da pasta assets: ao passar de um botão a outro, em tela modal
    std::string clickSound; // ao escolher
    std::string backSound;  // ao voltar com Esc ou com o controle
    GuiTemplate back;   // clique enviado por Esc, B/Círculo ou Start/Options em tela modal
    std::vector<std::pair<std::string, GuiTemplate>> keys; // idem, por outras ações de input.json
    std::string accept; // ação de input.json que, em tela modal, vale como Enter
    bool wrap = false;  // em tela modal, com as setas: depois do último botão vem o primeiro
    float music = 1;    // com ela aberta, quanto se ouve da música do jogo: 0 a 1
    std::vector<GuiElement> elements; // presas à tela inteira
};

// Lança std::runtime_error dizendo onde está o problema.
GuiScreen parseGuiScreen(std::string name, std::string_view json);

bool showsList(const GuiScreen& screen, std::string_view list); // alguma peça dela se repete para cada item desta lista

// Lança std::runtime_error se não for "#RRGGBB" ou "#RRGGBBAA". Vazio = transparente.
Color8 parseGuiColor(const std::string& text);

} // namespace eng
