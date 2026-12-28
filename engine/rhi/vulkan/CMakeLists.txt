find_package(Vulkan 1.3 REQUIRED)

engine_add_module(rhi_vulkan
    SOURCES
        src/vk_common.cpp
        src/vk_context.cpp
        src/vk_device.cpp
        src/vk_memory.cpp
        src/vk_pipeline.cpp
        src/vk_surface.cpp
        src/vk_swapchain.cpp
        src/vk_textures.cpp
        src/vk_transient.cpp
    DEPS Engine::rhi
    PRIVATE_DEPS Vulkan::Vulkan SDL3::SDL3-static)
if(MSVC) # sem Vulkan no computador, o programa ainda abre e explica o problema
    target_link_libraries(engine_rhi_vulkan INTERFACE delayimp)
    target_link_options(engine_rhi_vulkan INTERFACE /DELAYLOAD:vulkan-1.dll)
endif()
