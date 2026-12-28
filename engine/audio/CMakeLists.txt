engine_add_module(audio
    SOURCES src/audio.cpp
    DEPS Engine::core
    PRIVATE_DEPS miniaudio)
