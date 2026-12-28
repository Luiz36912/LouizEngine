#include "program.h"

#include <engine/core/bytes.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#endif

namespace eng {
namespace {

// Reduz tirando a média de cada área. As cores pesam conforme a opacidade.
ImageData resize(const ImageData& source, uint32_t size) {
    ImageData result{{size, size}, std::vector<std::byte>(size_t{size} * size * 4)};
    const double step = static_cast<double>(source.size.width) / size;
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) {
            const auto range = [&](uint32_t at) {
                const auto first = static_cast<uint32_t>(at * step);
                const auto last = static_cast<uint32_t>(std::ceil((at + 1) * step));
                return std::array{first, std::clamp(last, first + 1, source.size.width)};
            };
            const auto [left, right] = range(x);
            const auto [top, bottom] = range(y);
            std::array<double, 4> sum{};
            for (uint32_t v = top; v < bottom; ++v) {
                for (uint32_t u = left; u < right; ++u) {
                    const std::byte* pixel = &source.rgba[(size_t{v} * source.size.width + u) * 4];
                    const double alpha = std::to_integer<int>(pixel[3]);
                    for (size_t c = 0; c < 3; ++c) sum[c] += std::to_integer<int>(pixel[c]) * alpha;
                    sum[3] += alpha;
                }
            }
            std::byte* out = &result.rgba[(size_t{y} * size + x) * 4];
            const double count = static_cast<double>(right - left) * (bottom - top);
            for (size_t c = 0; c < 3; ++c) out[c] = static_cast<std::byte>(sum[3] > 0 ? std::lround(sum[c] / sum[3]) : 0);
            out[3] = static_cast<std::byte>(std::lround(sum[3] / count));
        }
    }
    return result;
}

} // namespace

void hideConsole(std::vector<std::byte>& program) {
    constexpr size_t kSubsystem = 4 + 20 + 68; // depois da assinatura "PE", do cabeçalho COFF e no opcional
    constexpr std::byte kConsole{3};
    constexpr std::byte kWindows{2};
    if (program.size() < 0x40 || program[0] != std::byte{'M'} || program[1] != std::byte{'Z'}) return;
    ByteReader header(std::span(program).subspan(0x3C, 4));
    const size_t start = header.u32();
    if (start + kSubsystem + 2 > program.size() || program[start] != std::byte{'P'} || program[start + 1] != std::byte{'E'}) return;
    if (program[start + kSubsystem] == kConsole) program[start + kSubsystem] = kWindows;
}

std::vector<IconImage> iconImages(const ImageData& source) {
    std::vector<IconImage> images;
    for (const uint32_t size : {256u, 64u, 48u, 32u, 24u, 16u}) {
        const ImageData image = resize(source, size);
        ByteWriter out;
        for (const uint32_t value : {40u, size, size * 2}) out.u32(value); // altura em dobro: cores e máscara
        out.u16(1);
        out.u16(32);
        for (int i = 0; i < 6; ++i) out.u32(0);
        for (uint32_t y = size; y-- > 0;) // de baixo para cima, em BGRA
            for (uint32_t x = 0; x < size; ++x) {
                const std::byte* pixel = &image.rgba[(size_t{y} * size + x) * 4];
                for (const size_t c : {2, 1, 0, 3}) out.u8(std::to_integer<uint8_t>(pixel[c]));
            }
        const size_t mask = size_t{(size + 31) / 32} * 4 * size; // vazia: a opacidade já diz tudo
        for (size_t i = 0; i < mask; ++i) out.u8(0);
        images.push_back({size, {out.data().begin(), out.data().end()}});
    }
    return images;
}

bool setProgramIcon(const std::filesystem::path& program, const std::vector<IconImage>& images) {
#ifdef _WIN32
    ByteWriter group; // o índice do .ico, com o número de cada imagem no lugar da posição
    group.u16(0);
    group.u16(1);
    group.u16(static_cast<uint16_t>(images.size()));
    HANDLE update = BeginUpdateResourceW(program.c_str(), FALSE);
    if (!update) return false;
    const WORD language = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
    bool valid = true;
    for (size_t i = 0; i < images.size(); ++i) {
        const IconImage& image = images[i];
        const auto bytes = static_cast<uint32_t>(image.data.size());
        const auto number = static_cast<uint16_t>(i + 1);
        group.u8(static_cast<uint8_t>(image.size)); // 256 é escrito como 0
        group.u8(static_cast<uint8_t>(image.size));
        group.u16(0);
        group.u16(1);
        group.u16(32);
        group.u32(bytes);
        group.u16(number);
        valid &= UpdateResourceW(update, RT_ICON, MAKEINTRESOURCEW(number), language,
                                 const_cast<std::byte*>(image.data.data()), bytes) != 0;
    }
    std::vector<std::byte> index(group.data().begin(), group.data().end());
    valid &= UpdateResourceW(update, RT_GROUP_ICON, MAKEINTRESOURCEW(1), language, index.data(),
                             static_cast<DWORD>(index.size())) != 0;
    return EndUpdateResourceW(update, valid ? FALSE : TRUE) != 0 && valid;
#else
    (void)program;
    (void)images;
    return false;
#endif
}

} // namespace eng
