# Partida: regras, servidor e cliente. Usada pelo server e pelo client.
engine_add_module(session
    SOURCES
        src/client_session.cpp
        src/driving.cpp
        src/game.cpp
        src/host.cpp
        src/server_parts.cpp
        src/server_session.cpp
        src/trust.cpp
    DEPS Engine::core Engine::ecs Engine::animation Engine::scene Engine::streaming Engine::scene_terrain Engine::terrain Engine::tiles Engine::scene_2d Engine::crypto Engine::network Engine::replication Engine::physics Engine::scene_navigation Engine::seating Engine::script Engine::gui Engine::save)
