#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Dados binários dentro de um texto: 4 letras a cada 3 bytes, com "=" no fim se faltarem.
std::string toBase64(std::span<const std::byte> data);
std::optional<std::vector<std::byte>> fromBase64(std::string_view text); // vazio se não for isto

} // namespace eng
