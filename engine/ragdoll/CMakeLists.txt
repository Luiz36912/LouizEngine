# Divide um esqueleto em partes rígidas ligadas por juntas, sem cena nem física.
engine_add_module(ragdoll
    SOURCES src/ragdoll_plan.cpp
    DEPS Engine::core Engine::assets Engine::animation)
