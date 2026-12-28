#pragma once
#include "vk_common.h"

#include <engine/rhi/device.h>

namespace eng::rhi::vk {

VkPipeline createGraphicsPipeline(VkDevice device, VkPipelineLayout layout, VkFormat screenFormat,
                                  const GraphicsPipelineDesc& desc);

} // namespace eng::rhi::vk
