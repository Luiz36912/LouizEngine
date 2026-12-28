# Progresso gravado em disco: da partida e de cada jogador.
engine_add_module(save
    SOURCES src/save_store.cpp
    DEPS Engine::core)
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(engine_save PUBLIC Threads::Threads) # std::async
endif()
