#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace eng::cli {

using Args = std::span<char* const>;

bool hasFlag(Args args, std::string_view name);

// Lê "--nome valor". Lança std::invalid_argument se o valor faltar ou for inválido.
std::optional<uint64_t> number(Args args, std::string_view name);

// Lê "--nome texto". Lança std::invalid_argument se o texto faltar.
std::optional<std::string_view> text(Args args, std::string_view name);

} // namespace eng::cli
