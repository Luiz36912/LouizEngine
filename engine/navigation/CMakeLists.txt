# Por onde dá para andar e o melhor caminho, sem cena nem física.
engine_add_module(navigation
    SOURCES
        src/avoidance.cpp
        src/map.cpp
        src/search.cpp
    DEPS Engine::core)
