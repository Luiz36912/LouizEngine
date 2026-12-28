engine_add_module(platform
    SOURCES
        src/filesystem.cpp
        src/gamepads.cpp
        src/image.cpp
        src/input.cpp
        src/window.cpp
    DEPS Engine::core
    PRIVATE_DEPS SDL3::SDL3-static)
