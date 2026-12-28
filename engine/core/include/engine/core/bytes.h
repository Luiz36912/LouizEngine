#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Dados binários para rede, sempre em little-endian, iguais em qualquer sistema.
class ByteWriter {
public:
    void u8(uint8_t value);
    void u16(uint16_t value);
    void u32(uint32_t value);
    void u64(uint64_t value);
    void f32(float value);
    void text(std::string_view value); // até 65535 bytes; lança std::length_error
    void bytes(std::span<const std::byte> value);

    size_t size() const { return data_.size(); }
    void clear() { data_.clear(); }
    std::span<const std::byte> data() const { return data_; }

private:
    std::vector<std::byte> data_;
};

// Leitura segura de dados não confiáveis: passar do fim ou ler um número não
// finito liga failed() e devolve zero, sem lançar exceção.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> data) : data_(data) {}

    uint8_t u8();
    uint16_t u16();
    uint32_t u32();
    uint64_t u64();
    float f32();
    std::string text();
    std::span<const std::byte> bytes(size_t size);

    size_t remaining() const { return data_.size(); }
    bool failed() const { return failed_; }
    void fail() {
        failed_ = true;
        data_ = {};
    }

private:
    uint64_t integer(size_t size);

    std::span<const std::byte> data_;
    bool failed_ = false;
};

// Resumo FNV-1a de 64 bits. Detecta diferenças; não protege contra má-fé.
uint64_t hashBytes(std::span<const std::byte> data, uint64_t seed = 0xCBF29CE484222325u);
uint64_t hashText(std::string_view text, uint64_t seed = 0xCBF29CE484222325u);

} // namespace eng
