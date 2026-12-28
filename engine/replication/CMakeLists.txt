engine_add_module(replication
    SOURCES
        src/replication_client.cpp
        src/replication_server.cpp
    DEPS Engine::core Engine::ecs Engine::scene)
