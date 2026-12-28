#pragma once
#include <engine/rhi/device.h>

#include <memory>

namespace eng::rhi {

// Lança std::runtime_error se não houver GPU compatível com Vulkan 1.3.
std::unique_ptr<Device> createVulkanDevice(const DeviceDesc& desc);

} // namespace eng::rhi
