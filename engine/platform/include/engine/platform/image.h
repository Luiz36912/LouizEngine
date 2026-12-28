#pragma once
#include <engine/core/image.h>

#include <cstddef>
#include <span>

namespace eng {

// Lança std::runtime_error se não for um PNG válido.
ImageData decodePng(std::span<const std::byte> file);
// PNG ou JPEG, reconhecido pelo começo do arquivo. Lança std::runtime_error se não for válido.
ImageData decodeImage(std::span<const std::byte> file);
// Um JPEG deste tamanho, para uma imagem que pode ser reaproveitada. Lança std::runtime_error se não for.
void decodeJpeg(std::span<const std::byte> file, Extent2D size, ImageData& image);

} // namespace eng
