find_package(Threads REQUIRED)

engine_add_module(textures
    SOURCES
        src/bc7.cpp
        src/pack.cpp
    DEPS Engine::core
    PRIVATE_DEPS Threads::Threads)
