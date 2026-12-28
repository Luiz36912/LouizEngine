# Bonecos moles e pedaços de coisas quebradas: física que só vale para a aparência, neste computador.
engine_add_module(scene_debris
    SOURCES src/chunks.cpp src/limp_bodies.cpp src/scene_debris.cpp src/surroundings.cpp
    DEPS Engine::core Engine::ecs Engine::scene Engine::physics Engine::fracture Engine::ragdoll Engine::scene_animation Engine::terrain Engine::tiles
    PRIVATE_DEPS Engine::scene_terrain Engine::scene_2d)
