#include "vk_transient.h"

#include <algorithm>

namespace eng::rhi::vk {
namespace {
constexpr size_t kChunkSize = 4 * 1024 * 1024;
constexpr size_t kAlignment = 16;
} // namespace

TransientArena::~TransientArena() {
    for (const Buffer& chunk : chunks_) destroyBuffer(context_, chunk);
}

TransientArena::Slice TransientArena::allocate(size_t size) {
    while (chunk_ < chunks_.size() && offset_ + size > chunks_[chunk_].size) {
        ++chunk_;
        offset_ = 0;
    }
    if (chunk_ == chunks_.size())
        chunks_.push_back(createBuffer(context_, std::max(size, kChunkSize),
                                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                       MemoryKind::Upload));

    const Buffer& chunk = chunks_[chunk_];
    const Slice result{{chunk.mapped + offset_, chunk.address + offset_}, chunk.handle, offset_};
    offset_ = (offset_ + size + kAlignment - 1) & ~(kAlignment - 1);
    return result;
}

void TransientArena::reset() {
    chunk_ = 0;
    offset_ = 0;
}

} // namespace eng::rhi::vk
