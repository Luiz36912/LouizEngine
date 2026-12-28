#include <engine/crypto/crypto.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <sys/random.h>
#include <sys/types.h>
#endif

#include <stdexcept>

namespace eng::crypto {

void random(std::span<std::byte> out) {
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(out.data()), static_cast<ULONG>(out.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0)
        return;
#else
    while (!out.empty()) {
        const ssize_t count = getrandom(out.data(), out.size(), 0);
        if (count > 0) out = out.subspan(static_cast<size_t>(count));
        else if (errno != EINTR) break;
    }
    if (out.empty()) return;
#endif
    throw std::runtime_error("o sistema não forneceu números aleatórios");
}

} // namespace eng::crypto
