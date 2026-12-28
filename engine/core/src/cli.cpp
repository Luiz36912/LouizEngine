#include <engine/core/cli.h>

#include <charconv>
#include <format>
#include <stdexcept>
#include <system_error>

namespace eng::cli {

bool hasFlag(Args args, std::string_view name) {
    for (const char* arg : args)
        if (name == arg) return true;
    return false;
}

std::optional<uint64_t> number(Args args, std::string_view name) {
    for (size_t i = 0; i < args.size(); ++i) {
        if (name != args[i]) continue;
        const std::string_view text = i + 1 < args.size() ? args[i + 1] : "";
        uint64_t value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size())
            throw std::invalid_argument(std::format("{} exige um número inteiro", name));
        return value;
    }
    return std::nullopt;
}

std::optional<std::string_view> text(Args args, std::string_view name) {
    for (size_t i = 0; i < args.size(); ++i) {
        if (name != args[i]) continue;
        if (i + 1 >= args.size()) throw std::invalid_argument(std::format("{} exige um valor", name));
        return args[i + 1];
    }
    return std::nullopt;
}

} // namespace eng::cli
