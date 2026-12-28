# Editor visual dos jogos. A biblioteca existe para os testes automáticos.
add_library(editor_panels STATIC
    actions.cpp
    asset_list.cpp
    console.cpp
    editor.cpp
    field_editor.cpp
    hierarchy.cpp
    inspector.cpp
    overlay.cpp
    part_preview.cpp
    terrain_tool.cpp
    tiles_tool.cpp
    viewport.cpp
    walk_overlay.cpp
    workspace.cpp)
target_include_directories(editor_panels PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(editor_panels PUBLIC Engine::play Engine::scene_edit Engine::scene_navigation Engine::scene_renderer Engine::scene_terrain Engine::terrain Engine::scene_2d Engine::tiles Engine::ui
                      PRIVATE Engine::gui_view Engine::exporter)
engine_target_defaults(editor_panels)

add_executable(editor main.cpp $<$<BOOL:${WIN32}>:${CMAKE_SOURCE_DIR}/cmake/utf8.manifest>)
target_link_libraries(editor PRIVATE editor_panels Engine::rhi_vulkan)
add_dependencies(editor engine_shaders client server) # os que ele exporta
engine_target_defaults(editor)
