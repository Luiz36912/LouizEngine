engine_add_module(scene_2d
    SOURCES src/components.cpp src/sprite_player.cpp
    DEPS Engine::core Engine::ecs Engine::scene Engine::tiles)
