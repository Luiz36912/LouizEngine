#include "vk_common.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_vulkan.h>

#include <format>
#include <stdexcept>

namespace eng::rhi::vk {

std::vector<const char*> surfaceExtensions() {
    uint32_t count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) throw std::runtime_error(std::format("Vulkan indisponível: {}", SDL_GetError()));
    return {names, names + count};
}

VkSurfaceKHR createSurface(VkInstance instance, const NativeWindow& window) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window.handle), instance, nullptr, &surface))
        throw std::runtime_error(std::format("SDL_Vulkan_CreateSurface falhou: {}", SDL_GetError()));
    return surface;
}

} // namespace eng::rhi::vk
