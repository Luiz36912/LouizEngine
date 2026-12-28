# Criptografia. Os algoritmos são da Monocypher; aqui só ficam o sorteio do sistema e o aperto de mão.
if(WIN32)
    set(random_library bcrypt)
endif()
engine_add_module(crypto
    SOURCES
        src/crypto.cpp
        src/handshake.cpp
        src/random.cpp
    DEPS Engine::core
    PRIVATE_DEPS monocypher ${random_library})
