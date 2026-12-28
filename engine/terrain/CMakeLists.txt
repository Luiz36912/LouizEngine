engine_add_module(terrain
    SOURCES
        src/brush.cpp
        src/data.cpp
        src/file.cpp
        src/generate.cpp
        src/library.cpp
        src/lod.cpp
        src/scatter.cpp
    DEPS Engine::core)
