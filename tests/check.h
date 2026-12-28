#pragma once
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

// Uma falha grave termina o teste com o motivo no console, em vez de abrir uma janela do
// Windows e ficar esperando alguém.
inline int prepareTests() {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // as falhas aparecem mesmo se o teste terminar de repente
#ifdef _MSC_VER
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#ifdef _DEBUG
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
#endif
    std::set_terminate([] {
        try {
            if (const auto error = std::current_exception()) std::rethrow_exception(error);
            std::fputs("terminate sem exceção\n", stderr);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "exceção não tratada: %s\n", error.what());
        } catch (...) {
            std::fputs("exceção desconhecida\n", stderr);
        }
        std::_Exit(3);
    });
    return 0;
}
inline int g_failures = prepareTests();

#define CHECK(expression)                                                                                              \
    do {                                                                                                               \
        if (!(expression)) {                                                                                           \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #expression);                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

inline int testResult() {
    if (g_failures == 0) std::puts("ok");
    return g_failures == 0 ? 0 : 1;
}

// Verdadeiro se f() lançar E (ou derivada).
template <class E, class F>
bool throws(F&& f) {
    try {
        f();
    } catch (const E&) {
        return true;
    }
    return false;
}
