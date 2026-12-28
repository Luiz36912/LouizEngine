engine_add_module(scene_edit
    SOURCES
        src/document.cpp
        src/gizmo.cpp
        src/ray.cpp
    DEPS Engine::core Engine::ecs Engine::scene)
