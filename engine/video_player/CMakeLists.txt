# Um vídeo tocando: a imagem em uma textura e o som junto.
engine_add_module(video_player
    SOURCES src/video_player.cpp
    DEPS Engine::core Engine::audio Engine::rhi Engine::video)
