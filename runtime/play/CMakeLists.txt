# A partida vista por uma pessoa: comandos, câmera, telas e som. Usada pelo client e pelo editor.
engine_add_module(play
    SOURCES
        src/fly_camera.cpp
        src/input_filter.cpp
        src/mouse_focus.cpp
        src/look.cpp
        src/play_view.cpp
        src/preferences.cpp
        src/rig_camera.cpp
        src/ropes.cpp
    DEPS Engine::session Engine::platform Engine::input Engine::renderer Engine::rhi Engine::ui Engine::gui_view Engine::scene_renderer
    PRIVATE_DEPS Engine::audio Engine::gui Engine::scene_audio Engine::scene_video Engine::subtitles)
