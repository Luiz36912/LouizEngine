# Personagens que andam sozinhos até um lugar.
engine_add_module(scene_navigation
    SOURCES src/walkers.cpp
    DEPS Engine::navigation Engine::physics Engine::scene)
