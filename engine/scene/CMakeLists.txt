engine_add_module(scene
    SOURCES
        src/audience.cpp
        src/fields.cpp
        src/hierarchy.cpp
        src/objects.cpp
        src/registry.cpp
        src/scene.cpp
    DEPS Engine::core Engine::ecs)
