# rhi: interface gráfica abstrata, só headers. Nenhum tipo do Vulkan aparece aqui.
add_library(engine_rhi INTERFACE)
add_library(Engine::rhi ALIAS engine_rhi)
target_include_directories(engine_rhi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(engine_rhi INTERFACE Engine::core)

add_subdirectory(vulkan)
