#include "vk_common.h"

#include <vulkan/vk_enum_string_helper.h>

#include <format>
#include <stdexcept>

namespace eng::rhi::vk {

void check(VkResult result, const char* call) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::format("{} falhou: {}", call, string_VkResult(result)));
}

} // namespace eng::rhi::vk
