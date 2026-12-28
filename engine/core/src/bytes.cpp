#include <engine/core/bytes.h>

#include <bit>
#include <cmath>
#include <stdexcept>

namespace eng {
namespace {

void append(std::vector<std::byte>& out, uint64_t value, size_t size) {
    for (size_t i = 0; i < size; ++i) out.push_back(static_cast<std::byte>(value >> (8 * i)));
}

} // namespace

void ByteWriter::u8(uint8_t value) { append(data_, value, 1); }
void ByteWriter::u16(uint16_t value) { append(data_, value, 2); }
void ByteWriter::u32(uint32_t value) { append(data_, value, 4); }
void ByteWriter::u64(uint64_t value) { append(data_, value, 8); }
void ByteWriter::f32(float value) { u32(std::bit_cast<uint32_t>(value)); }
void ByteWriter::text(std::string_view value) {
    if (value.size() > UINT16_MAX) throw std::length_error("texto longo demais para a rede");
    u16(static_cast<uint16_t>(value.size()));
    bytes(std::as_bytes(std::span(value)));
}
void ByteWriter::bytes(std::span<const std::byte> value) { data_.insert(data_.end(), value.begin(), value.end()); }

uint64_t ByteReader::integer(size_t size) {
    const auto source = bytes(size);
    uint64_t value = 0;
    for (size_t i = 0; i < source.size(); ++i) value |= std::to_integer<uint64_t>(source[i]) << (8 * i);
    return value;
}
uint8_t ByteReader::u8() { return static_cast<uint8_t>(integer(1)); }
uint16_t ByteReader::u16() { return static_cast<uint16_t>(integer(2)); }
uint32_t ByteReader::u32() { return static_cast<uint32_t>(integer(4)); }
uint64_t ByteReader::u64() { return integer(8); }
float ByteReader::f32() {
    const float value = std::bit_cast<float>(u32());
    if (std::isfinite(value)) return value;
    fail();
    return 0;
}
std::string ByteReader::text() {
    const auto source = bytes(u16());
    return {reinterpret_cast<const char*>(source.data()), source.size()};
}
std::span<const std::byte> ByteReader::bytes(size_t size) {
    if (size > data_.size()) {
        fail();
        return {};
    }
    const auto result = data_.first(size);
    data_ = data_.subspan(size);
    return result;
}

uint64_t hashBytes(std::span<const std::byte> data, uint64_t seed) {
    for (const std::byte value : data) seed = (seed ^ std::to_integer<uint64_t>(value)) * 0x100000001B3u;
    return seed;
}
uint64_t hashText(std::string_view text, uint64_t seed) { return hashBytes(std::as_bytes(std::span(text)), seed); }

} // namespace eng
