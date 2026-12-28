#include <engine/core/log.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace eng::log {
namespace {

std::atomic<Level> g_level{Level::Info};
std::mutex g_mutex;
std::function<void(Level, std::string_view)> g_listener; // protegido por g_mutex

const char* levelName(Level level) {
    switch (level) {
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO ";
    case Level::Warn: return "AVISO";
    case Level::Error: return "ERRO ";
    }
    return "?";
}

std::chrono::steady_clock::time_point startTime() {
    static const auto start = [] {
#ifdef _WIN32
        SetConsoleOutputCP(CP_UTF8);
#endif
        return std::chrono::steady_clock::now();
    }();
    return start;
}

} // namespace

void setLevel(Level level) { g_level.store(level, std::memory_order_relaxed); }
bool enabled(Level level) { return level >= g_level.load(std::memory_order_relaxed); }

void setListener(std::function<void(Level, std::string_view)> listener) {
    const std::scoped_lock lock(g_mutex);
    g_listener = std::move(listener);
}

void write(Level level, std::string_view message) {
    const auto start = startTime();
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    const std::string line = std::format("[{:9.3f}] {} {}\n", elapsed.count(), levelName(level), message);

    const std::scoped_lock lock(g_mutex);
    std::FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fwrite(line.data(), 1, line.size(), out);
    std::fflush(out);
    if (g_listener) g_listener(level, message);
}

} // namespace eng::log
