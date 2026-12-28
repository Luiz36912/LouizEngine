#pragma once
#include <engine/core/image.h>

namespace eng {

// Leva a cor das bordas de um desenho para os pontos invisíveis em volta. Muitos programas gravam preto neles, e esse
// preto apareceria como um contorno quando a imagem fosse ampliada ou reduzida.
void spreadEdges(ImageData& image);

} // namespace eng
