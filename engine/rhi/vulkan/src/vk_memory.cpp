#include "vk_memory.h"

#include <array>
#include <stdexcept>

namespace eng::rhi::vk {

VkDeviceMemory allocateMemory(const Context& context, const VkMemoryRequirements& requirements, MemoryKind kind,
                              bool deviceAddress) {
    constexpr VkMemoryPropertyFlags host =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    // Em ordem de preferência.
    const std::array<VkMemoryPropertyFlags, 2> wanted =
        kind == MemoryKind::Gpu ? std::array<VkMemoryPropertyFlags, 2>{VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0}
                                : std::array<VkMemoryPropertyFlags, 2>{host | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, host};

    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;

    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(context.gpu, &properties);
    for (const VkMemoryPropertyFlags flagsWanted : wanted) {
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            const bool allowed = requirements.memoryTypeBits & (1u << i);
            if (!allowed || (properties.memoryTypes[i].propertyFlags & flagsWanted) != flagsWanted) continue;

            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            info.pNext = deviceAddress ? &flags : nullptr;
            info.allocationSize = requirements.size;
            info.memoryTypeIndex = i;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            if (vkAllocateMemory(context.device, &info, nullptr, &memory) == VK_SUCCESS) return memory;
            // Heap cheio: tenta o próximo tipo.
        }
    }
    throw std::runtime_error("memória da GPU esgotada");
}

Buffer createBuffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage, MemoryKind kind) {
    Buffer buffer;
    buffer.size = size;

    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(context.device, &info, nullptr, &buffer.handle), "vkCreateBuffer");

    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(context.device, buffer.handle, &requirements);
    buffer.memory = allocateMemory(context, requirements, kind, true);
    check(vkBindBufferMemory(context.device, buffer.handle, buffer.memory, 0), "vkBindBufferMemory");

    if (kind == MemoryKind::Upload) {
        void* mapped = nullptr;
        check(vkMapMemory(context.device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
        buffer.mapped = static_cast<std::byte*>(mapped);
    }

    VkBufferDeviceAddressInfo address{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    address.buffer = buffer.handle;
    buffer.address = vkGetBufferDeviceAddress(context.device, &address);
    return buffer;
}

void destroyBuffer(const Context& context, const Buffer& buffer) {
    vkDestroyBuffer(context.device, buffer.handle, nullptr);
    vkFreeMemory(context.device, buffer.memory, nullptr); // também desfaz o mapeamento
}

} // namespace eng::rhi::vk
