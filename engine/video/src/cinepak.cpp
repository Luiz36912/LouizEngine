#include <engine/video/cinepak.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>

namespace eng {
namespace {

constexpr size_t kMaxStrips = 32;

// Aqui os números vêm com o byte maior antes.
class Reader {
public:
    explicit Reader(std::span<const std::byte> data) : data_(data) {}

    size_t left() const { return data_.size(); }
    std::span<const std::byte> take(size_t size) {
        if (size > data_.size()) throw std::runtime_error("quadro de vídeo cortado");
        const auto result = data_.first(size);
        data_ = data_.subspan(size);
        return result;
    }
    uint32_t number(size_t size) {
        uint32_t value = 0;
        for (const std::byte part : take(size)) value = value << 8 | std::to_integer<uint32_t>(part);
        return value;
    }

private:
    std::span<const std::byte> data_;
};

// Bits em grupos de 32, no meio dos outros dados.
class Flags {
public:
    explicit Flags(Reader& in) : in_(in) {}
    bool next() {
        if (mask_ == 0) {
            bits_ = in_.number(4);
            mask_ = 0x80000000;
        }
        const bool set = (bits_ & mask_) != 0;
        mask_ >>= 1;
        return set;
    }

private:
    Reader& in_;
    uint32_t bits_ = 0;
    uint32_t mask_ = 0;
};

uint32_t colorOf(int light, int blue, int red) {
    const auto part = [](int value) { return static_cast<uint32_t>(std::clamp(value, 0, 255)); };
    return part(light + red * 2) | part(light - blue / 2 - red) << 8 | part(light + blue * 2) << 16 | 0xFF000000u;
}

template <class Book>
void readBook(std::span<const std::byte> data, uint32_t kind, Book& book) {
    Reader in(data);
    Flags flags(in);
    const bool some = (kind & 1) != 0; // só os marcados mudam
    const bool gray = (kind & 4) != 0;
    for (auto& cell : book) {
        if (in.left() == 0) return;
        if (some && !flags.next()) continue;
        const auto lights = in.take(4);
        const int blue = gray ? 0 : static_cast<int8_t>(in.number(1));
        const int red = gray ? 0 : static_cast<int8_t>(in.number(1));
        for (size_t i = 0; i < 4; ++i) cell[i] = colorOf(std::to_integer<int>(lights[i]), blue, red);
    }
}

} // namespace

CinepakDecoder::CinepakDecoder(Extent2D size) {
    image_.size = size;
    image_.rgba.resize(size_t{size.width} * size.height * 4);
    for (uint32_t y = 0; y < size.height; ++y)
        for (uint32_t x = 0; x < size.width; ++x) put(x, y, 0xFF000000u);
}

void CinepakDecoder::put(uint32_t x, uint32_t y, uint32_t color) {
    if (x >= image_.size.width || y >= image_.size.height) return; // os blocos passam da borda
    const std::array bytes{static_cast<std::byte>(color), static_cast<std::byte>(color >> 8), static_cast<std::byte>(color >> 16),
                           static_cast<std::byte>(color >> 24)};
    std::memcpy(image_.rgba.data() + (size_t{y} * image_.size.width + x) * 4, bytes.data(), bytes.size());
}

void CinepakDecoder::drawBlocks(std::span<const std::byte> data, uint32_t kind, const Strip& strip, uint32_t top, uint32_t bottom) {
    Reader in(data);
    Flags flags(in);
    const bool some = (kind & 1) != 0;      // os outros blocos ficam como estavam
    const bool allSmooth = (kind & 2) != 0; // sem dizer bloco a bloco
    for (uint32_t y = top; y < bottom; y += 4)
        for (uint32_t x = 0; x < image_.size.width; x += 4) {
            if (some && !flags.next()) continue;
            if (allSmooth || !flags.next()) {
                const Cell& cell = strip.smooth[in.number(1)];
                for (uint32_t i = 0; i < 16; ++i) put(x + i % 4, y + i / 4, cell[i / 8 * 2 + i % 4 / 2]);
            } else {
                for (uint32_t part = 0; part < 4; ++part) {
                    const Cell& cell = strip.sharp[in.number(1)];
                    for (uint32_t i = 0; i < 4; ++i) put(x + part % 2 * 2 + i % 2, y + part / 2 * 2 + i / 2, cell[i]);
                }
            }
        }
}

void CinepakDecoder::decode(std::span<const std::byte> frame) {
    Reader in(frame);
    const uint32_t flags = in.number(1);
    in.take(3 + 2 + 2); // tamanhos, já conhecidos
    const size_t count = in.number(2);
    if (count > kMaxStrips) throw std::runtime_error("quadro de vídeo inválido");
    if (strips_.size() < count) strips_.resize(count);
    uint32_t before = 0; // onde terminou a faixa de cima
    for (size_t i = 0; i < count; ++i) {
        if (i > 0 && (flags & 1) == 0) strips_[i] = strips_[i - 1];
        in.take(2); // tipo
        const size_t size = in.number(2);
        uint32_t top = in.number(2);
        in.take(2);
        uint32_t bottom = in.number(2);
        in.take(2);
        if (top == 0) { // a partir da de cima
            top = before;
            bottom += before;
        }
        before = bottom;
        if (size < 12) throw std::runtime_error("quadro de vídeo inválido");
        Reader strip(in.take(std::min(size - 12, in.left())));
        while (strip.left() >= 4) {
            const uint32_t kind = strip.number(1);
            const size_t length = strip.number(3);
            if (length < 4) throw std::runtime_error("quadro de vídeo inválido");
            const auto data = strip.take(std::min(length - 4, strip.left()));
            if ((kind & 0xF8) == 0x20) readBook(data, kind, (kind & 2) != 0 ? strips_[i].smooth : strips_[i].sharp);
            else if (kind >= 0x30 && kind <= 0x32) drawBlocks(data, kind, strips_[i], top, std::min(bottom, image_.size.height));
        }
    }
}

} // namespace eng
