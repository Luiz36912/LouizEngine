# Telas dos jogos: arquivos, valores e arrumação. Não desenha nada; o servidor também usa.
engine_add_module(gui
    SOURCES
        src/dot_font.cpp
        src/layout.cpp
        src/library.cpp
        src/quads.cpp
        src/resolve.cpp
        src/screen.cpp
        src/state.cpp
        src/store.cpp
        src/template.cpp
    DEPS Engine::core
    PRIVATE_DEPS Engine::scene)
