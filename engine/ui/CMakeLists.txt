# Dear ImGui sobre platform e rhi, para o editor e as telas dos jogos.
engine_add_module(ui
    SOURCES src/ui.cpp
    DEPS Engine::core Engine::rhi imgui
    PRIVATE_DEPS Engine::platform)
add_custom_command(TARGET engine_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/fonts"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${ENGINE_UI_FONT}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/fonts/ui.ttf"
    VERBATIM)
add_dependencies(engine_ui engine_shaders)
