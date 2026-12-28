#pragma once
#include <format>
#include <functional>
#include <string_view>
#include <utility>

namespace eng::log {

enum class Level { Debug, Info, Warn, Error };

void setLevel(Level level);
bool enabled(Level level);
// Recebe também cada mensagem, de qualquer thread, uma por vez; não pode escrever no log.
// Vazio = nenhum.
void setListener(std::function<void(Level, std::string_view)> listener);
void write(Level level, std::string_view message); // pode ser chamada de qualquer thread

template <class... Args>
void print(Level level, std::format_string<Args...> fmt, Args&&... args) {
    if (enabled(level)) write(level, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void debug(std::format_string<Args...> fmt, Args&&... args) {
    print(Level::Debug, fmt, std::forward<Args>(args)...);
}
template <class... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    print(Level::Info, fmt, std::forward<Args>(args)...);
}
template <class... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    print(Level::Warn, fmt, std::forward<Args>(args)...);
}
template <class... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    print(Level::Error, fmt, std::forward<Args>(args)...);
}

} // namespace eng::log
