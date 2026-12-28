add_executable(client
    main.cpp
    start_menu.cpp
    $<$<BOOL:${WIN32}>:${CMAKE_SOURCE_DIR}/cmake/utf8.manifest>)
target_link_libraries(client PRIVATE Engine::play Engine::scene_renderer Engine::rhi_vulkan Engine::ui)
add_dependencies(client engine_shaders)
engine_target_defaults(client)
