# Os vídeos da cena, no lugar da textura de um modelo.
engine_add_module(scene_video
    SOURCES src/scene_video.cpp
    DEPS Engine::core Engine::ecs Engine::audio Engine::rhi Engine::video_player
    PRIVATE_DEPS Engine::scene)
