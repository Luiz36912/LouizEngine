#pragma once
#include "vk_context.h"

#include <cstddef>

namespace eng::rhi::vk {

enum class MemoryKind {
    Gpu,    // só a GPU acessa
    Upload, // CPU escreve, GPU lê; fica na memória de vídeo quando possível
};

// Uma alocação por recurso: simples e suficiente para poucos recursos grandes.
// Os drivers garantem só ~4096 alocações; com muitos assets, sub-alocar aqui.
VkDeviceMemory allocateMemory(const Context& context, const VkMemoryRequirements& requirements, MemoryKind kind,
                              bool deviceAddress);

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    std::byte* mapped = nullptr; // só em Upload
    VkDeviceSize size = 0;
};

Buffer createBuffer(const Context& context, VkDeviceSize size, VkBufferUsageFlags usage, MemoryKind kind);
void destroyBuffer(const Context& context, const Buffer& buffer);

} // namespace eng::rhi::vk
