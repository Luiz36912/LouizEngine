# Poses e misturas de animações, sem cena nem gráficos.
engine_add_module(animation
    SOURCES
        src/animator.cpp
        src/legs.cpp
        src/library.cpp
        src/pose.cpp
        src/pose_data.cpp
    DEPS Engine::core Engine::assets)
