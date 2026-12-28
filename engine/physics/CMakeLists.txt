engine_add_module(physics
    SOURCES
        src/character.cpp
        src/joints.cpp
        src/physics_world.cpp
        src/shapes.cpp
        src/vehicles.cpp
    DEPS Engine::core Engine::ecs Engine::assets Engine::scene Engine::terrain Engine::scene_terrain Engine::tiles Engine::scene_2d
    PRIVATE_DEPS Jolt::Jolt)
