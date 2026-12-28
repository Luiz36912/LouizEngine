# Parte malhas em pedaços fechados, sem cena, física nem gráficos.
engine_add_module(fracture
    SOURCES src/shatter.cpp
    DEPS Engine::core Engine::assets)
