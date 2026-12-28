#pragma once
#include "vk_memory.h"

#include <engine/rhi/device.h>

#include <vector>

namespace eng::rhi::vk {

// Memória temporária de um quadro: alocar é só avançar um ponteiro.
// Cresce quando preciso e é reaproveitada no quadro seguinte.
class TransientArena {
public:
    explicit TransientArena(const Context& context) : context_(context) {}
    ~TransientArena();
    TransientArena(const TransientArena&) = delete;
    TransientArena& operator=(const TransientArena&) = delete;

    struct Slice {
        Transient memory;
        VkBuffer buffer = VK_NULL_HANDLE; // onde a memória está, para cópias
        VkDeviceSize offset = 0;
    };
    Slice allocate(size_t size);
    void reset(); // somente quando a GPU terminou o quadro

private:
    const Context& context_;
    std::vector<Buffer> chunks_;
    size_t chunk_ = 0;
    size_t offset_ = 0;
};

} // namespace eng::rhi::vk
