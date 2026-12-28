#pragma once
#include <engine/core/image.h>

namespace eng {

// Comprime uma imagem de cor no formato da placa de vídeo, com as versões reduzidas para distância. Ocupa um quarto da
// memória e sobe bem mais rápido. Divide o trabalho em algumas linhas de execução.
// Lança std::invalid_argument se o tamanho não conferir com os dados.
PackedImage packImage(const ImageData& image);

} // namespace eng
