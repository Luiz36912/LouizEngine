find_package(Threads REQUIRED)

engine_add_module(scene_renderer
    SOURCES src/asset_loader.cpp src/plant_fields.cpp src/scene_renderer.cpp src/spread_edges.cpp
    DEPS Engine::renderer Engine::scene Engine::scene_animation Engine::scene_particles Engine::scene_terrain Engine::terrain Engine::scene_2d Engine::tiles Engine::scene_debris
    PRIVATE_DEPS Engine::assets Engine::platform Engine::textures Threads::Threads)
