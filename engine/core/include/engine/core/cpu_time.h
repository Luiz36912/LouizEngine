#pragma once
#include <chrono>

namespace eng {

// Quanto a thread atual já processou. Não conta a espera enquanto o sistema atende outros programas.
std::chrono::nanoseconds threadCpuTime();

} // namespace eng
