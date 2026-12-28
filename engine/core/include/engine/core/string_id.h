#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace eng {

// Texto trocado por um número: comparar e indexar custa o mesmo que um inteiro.
// O número vale só nesta execução; arquivos e rede usam sempre o texto.
class StringId {
public:
    StringId() = default; // texto vazio
    explicit StringId(std::string_view text);

    const std::string& text() const; // referência válida até o fim do programa
    uint32_t value() const { return value_; } // pequeno e sequencial: serve de índice
    bool empty() const { return value_ == 0; }
    bool operator==(const StringId&) const = default;

private:
    uint32_t value_ = 0;
};

} // namespace eng
