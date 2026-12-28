#include <engine/platform/image.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_surface.h>

#include <cstring>
#include <format>
#include <memory>
#include <stdexcept>

namespace eng {
namespace {

// O tamanho fica no primeiro trecho "SOF" do arquivo.
Extent2D jpegSize(std::span<const std::byte> file) {
    const auto byte = [&](size_t at) { return std::to_integer<uint32_t>(file[at]); };
    for (size_t at = 2; at + 9 <= file.size() && byte(at) == 0xff;) {
        const uint32_t kind = byte(at + 1);
        if (kind == 0xff) { // enchimento entre trechos
            ++at;
            continue;
        }
        if (kind >= 0xc0 && kind <= 0xcf && kind != 0xc4 && kind != 0xc8 && kind != 0xcc)
            return {byte(at + 7) << 8 | byte(at + 8), byte(at + 5) << 8 | byte(at + 6)};
        at += 2 + (byte(at + 2) << 8 | byte(at + 3));
    }
    throw std::runtime_error("imagem JPEG inválida: sem tamanho");
}

} // namespace

ImageData decodePng(std::span<const std::byte> file) {
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    const auto fail = [] { throw std::runtime_error(std::format("imagem PNG inválida: {}", SDL_GetError())); };

    SDL_IOStream* stream = SDL_IOFromConstMem(file.data(), file.size());
    if (!stream) fail();
    const Surface original(SDL_LoadPNG_IO(stream, true), SDL_DestroySurface);
    if (!original) fail();
    const Surface surface(SDL_ConvertSurface(original.get(), SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
    if (!surface) fail();

    ImageData image;
    image.size = {static_cast<uint32_t>(surface->w), static_cast<uint32_t>(surface->h)};
    const size_t row = size_t{image.size.width} * 4;
    image.rgba.resize(row * image.size.height);
    for (size_t y = 0; y < image.size.height; ++y) // as linhas da SDL podem ter folga no fim
        std::memcpy(image.rgba.data() + y * row,
                    static_cast<const std::byte*>(surface->pixels) + y * static_cast<size_t>(surface->pitch), row);
    return image;
}

ImageData decodeImage(std::span<const std::byte> file) {
    if (file.size() < 2 || file[0] != std::byte{0xff} || file[1] != std::byte{0xd8}) return decodePng(file);
    ImageData image;
    decodeJpeg(file, jpegSize(file), image);
    return image;
}

void decodeJpeg(std::span<const std::byte> file, Extent2D size, ImageData& image) {
    const int width = static_cast<int>(size.width);
    image.size = size;
    image.rgba.resize(size_t{size.width} * size.height * 4);
    if (!SDL_ConvertPixels(width, static_cast<int>(size.height), SDL_PIXELFORMAT_MJPG, file.data(), static_cast<int>(file.size()),
                           SDL_PIXELFORMAT_RGBA32, image.rgba.data(), width * 4))
        throw std::runtime_error(std::format("imagem JPEG inválida: {}", SDL_GetError()));
}

} // namespace eng
