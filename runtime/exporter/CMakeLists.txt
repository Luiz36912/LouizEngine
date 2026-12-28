# Transforma um jogo em uma pasta pronta para distribuir. Usado pelo editor e pelo programa exporter.
engine_add_module(exporter
    SOURCES
        src/check.cpp
        src/exporter.cpp
        src/program.cpp
    DEPS Engine::core
    PRIVATE_DEPS Engine::session Engine::platform Engine::subtitles Engine::video)

add_executable(exporter main.cpp $<$<BOOL:${WIN32}>:${CMAKE_SOURCE_DIR}/cmake/utf8.manifest>)
target_link_libraries(exporter PRIVATE Engine::exporter Engine::platform)
add_dependencies(exporter client server)
engine_target_defaults(exporter)
