# Sentar, dirigir e sair.
engine_add_module(seating
    SOURCES src/seats.cpp
    DEPS Engine::physics Engine::scene)
