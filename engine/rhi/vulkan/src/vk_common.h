#pragma once
#include <engine/core/types.h>

#include <vulkan/vulkan.h>

#include <vector>

namespace eng::rhi::vk {

// Lança std::runtime_error se o resultado não for VK_SUCCESS.
void check(VkResult result, const char* call);

// Superfície de desenho da janela (vk_surface.cpp, único arquivo do rhi que conhece a SDL).
std::vector<const char*> surfaceExtensions();
VkSurfaceKHR createSurface(VkInstance instance, const NativeWindow& window);

} // namespace eng::rhi::vk
