engine_add_module(renderer
    SOURCES
        src/camera.cpp
        src/cascades.cpp
        src/culling.cpp
        src/lamp_grid.cpp
        src/lamp_shadows.cpp
        src/light_probes.cpp
        src/passes.cpp
        src/renderer.cpp
        src/sprite_pass.cpp
        src/surroundings_pass.cpp
        src/terrain_pass.cpp
    DEPS Engine::core Engine::assets Engine::particles Engine::rhi Engine::terrain)
