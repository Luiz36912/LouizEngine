find_package(Threads REQUIRED)

engine_add_module(streaming
    SOURCES
        src/builder.cpp
        src/parts.cpp
    DEPS Engine::core Engine::ecs Engine::scene
    PRIVATE_DEPS Threads::Threads)
