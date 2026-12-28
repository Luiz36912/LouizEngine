# Desenha as telas dos jogos e recebe os cliques, com o Dear ImGui.
engine_add_module(gui_view
    SOURCES src/dot_letters.cpp src/gui_view.cpp
    DEPS Engine::core Engine::ecs Engine::audio Engine::gui Engine::rhi Engine::renderer Engine::platform Engine::ui Engine::video_player
    PRIVATE_DEPS Engine::scene)
