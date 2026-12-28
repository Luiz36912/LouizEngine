#pragma once
#include <engine/core/image.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Uma fonte desenhada ponto a ponto: uma imagem com quadros iguais, um por letra, que aparecem com as cores que têm.
struct DotFont {
    std::string image;            // PNG, na pasta assets
    uint32_t width = 0;           // de cada quadro, em pontos
    uint32_t height = 0;          // a de uma linha de texto
    uint32_t advance = 0;         // quanto cada letra ocupa na linha
    std::vector<char32_t> letters; // na ordem dos quadros: da esquerda para a direita, de cima para baixo

    int find(char32_t letter) const; // o número do quadro; -1 se não houver
};

// Lança std::runtime_error com o motivo.
DotFont parseDotFont(std::string_view json);

// Quantos pixels tem cada ponto em uma linha desta altura. Se um número inteiro ficar até um oitavo abaixo, é ele: assim todos os pontos saem iguais.
float dotScale(const DotFont& font, float line);

// Um quadro neste tamanho, em pixels. Cada pixel leva a média dos pontos que cobre: os pontos ficam inteiros, sem se misturar com os vizinhos.
ImageData drawDots(const DotFont& font, const ImageData& sheet, uint32_t letter, Extent2D size);

} // namespace eng
