# Lê vídeos AVI. Não toca nem mostra: isso é do video_player.
engine_add_module(video
    SOURCES
        src/avi.cpp
        src/cinepak.cpp
        src/movie.cpp
    DEPS Engine::core
    PRIVATE_DEPS Engine::platform)
