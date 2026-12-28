engine_add_module(script
    SOURCES
        src/api.cpp
        src/names.cpp
        src/scripts.cpp
        src/values.cpp
        src/vm.cpp
    DEPS Engine::core Engine::ecs Engine::animation Engine::scene Engine::physics Engine::scene_navigation Engine::scene_terrain Engine::terrain Engine::scene_2d Engine::tiles Engine::seating Engine::gui Engine::save
    PRIVATE_DEPS Luau.Compiler Luau.VM Luau.CodeGen)
