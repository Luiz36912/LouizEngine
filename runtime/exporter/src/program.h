#pragma once
#include <engine/core/image.h>

#include <cstddef>
#include <filesystem>
#include <vector>

namespace eng {

// Um .exe que abre sem a janela preta do console. Outros formatos ficam como estão.
void hideConsole(std::vector<std::byte>& program);

// O conteúdo de um .ico, com as imagens nos tamanhos que o Windows usa.
struct IconImage {
    uint32_t size = 0;
    std::vector<std::byte> data; // BITMAPINFOHEADER, pixels e máscara
};
std::vector<IconImage> iconImages(const ImageData& source);

// Troca o ícone de um .exe. Só faz algo no Windows; devolve false se não pôde.
bool setProgramIcon(const std::filesystem::path& program, const std::vector<IconImage>& images);

} // namespace eng
