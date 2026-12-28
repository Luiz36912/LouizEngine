#include <engine/rhi/vulkan/vulkan_device.h>

#include "vk_context.h"
#include "vk_memory.h"
#include "vk_pipeline.h"
#include "vk_swapchain.h"
#include "vk_textures.h"
#include "vk_transient.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <vector>

namespace eng::rhi {
namespace vk {
namespace {

constexpr uint32_t kFramesInFlight = 2; // CPU prepara um quadro enquanto a GPU desenha o anterior
constexpr VkDeviceSize kMostUploads = 128 * 1024 * 1024; // à espera do próximo quadro

struct Frame {
    explicit Frame(const Context& context) : transient(context) {}

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkFence finished = VK_NULL_HANDLE;
    TransientArena transient;
};

// Recurso descartado, à espera de a GPU terminar os quadros que podem usá-lo.
struct Garbage {
    uint64_t lastFrame = 0;
    Buffer buffer;
    TextureHandle texture;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkCommandPool commands = VK_NULL_HANDLE;
};

// Cópias para a GPU desde o último quadro. Vão todas juntas, logo antes do quadro que as usa.
struct Uploads {
    VkCommandPool pool = VK_NULL_HANDLE; // vazio se não há nenhuma
    VkCommandBuffer commands = VK_NULL_HANDLE;
    std::vector<Buffer> staging;
    VkDeviceSize bytes = 0;
};

class VulkanDevice final : public Device, private CommandList {
public:
    explicit VulkanDevice(const DeviceDesc& desc)
        : context_(desc.window, desc.validation), swapchain_(context_, desc.vsync), size_(desc.size),
          textures_(context_) {
        for (uint32_t i = 0; i < kFramesInFlight; ++i) {
            Frame& frame = frames_.emplace_back(context_);
            createCommands(frame.pool, frame.commands);

            const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            check(vkCreateSemaphore(context_.device, &semaphore, nullptr, &frame.acquired), "vkCreateSemaphore");

            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            check(vkCreateFence(context_.device, &fence, nullptr, &frame.finished), "vkCreateFence");
        }

        const VkPushConstantRange push{VK_SHADER_STAGE_ALL_GRAPHICS, 0, kMaxPushConstants};
        const VkDescriptorSetLayout set = textures_.layout();
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &set;
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &push;
        check(vkCreatePipelineLayout(context_.device, &layout, nullptr, &pipelineLayout_), "vkCreatePipelineLayout");
    }

    ~VulkanDevice() override {
        vkDeviceWaitIdle(context_.device);
        for (const Garbage& garbage : garbage_) { // a tabela libera as texturas
            destroyBuffer(context_, garbage.buffer);
            vkDestroyPipeline(context_.device, garbage.pipeline, nullptr);
            vkDestroyCommandPool(context_.device, garbage.commands, nullptr);
        }
        for (const Buffer& staging : uploads_.staging) destroyBuffer(context_, staging);
        vkDestroyCommandPool(context_.device, uploads_.pool, nullptr);
        for (const Buffer& buffer : buffers_) destroyBuffer(context_, buffer);
        for (VkPipeline pipeline : pipelines_) vkDestroyPipeline(context_.device, pipeline, nullptr);
        vkDestroyPipelineLayout(context_.device, pipelineLayout_, nullptr);
        for (const Frame& frame : frames_) {
            vkDestroyFence(context_.device, frame.finished, nullptr);
            vkDestroySemaphore(context_.device, frame.acquired, nullptr);
            vkDestroyCommandPool(context_.device, frame.pool, nullptr);
        }
    }

    PipelineHandle createPipeline(const GraphicsPipelineDesc& desc) override {
        pipelines_.push_back(createGraphicsPipeline(context_.device, pipelineLayout_, swapchain_.format(), desc));
        return {static_cast<uint32_t>(pipelines_.size())};
    }

    BufferHandle createBuffer(std::span<const std::byte> data) override {
        if (data.empty()) throw std::invalid_argument("createBuffer: dados vazios");
        const Buffer buffer = vk::createBuffer(context_, data.size(),
                                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                               MemoryKind::Gpu);
        upload(data, [&](VkCommandBuffer commands, const Buffer& staging) {
            const VkBufferCopy region{0, 0, staging.size};
            vkCmdCopyBuffer(commands, staging.handle, buffer.handle, 1, &region);
            VkMemoryBarrier2 visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            visible.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            visible.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            visible.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            visible.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
            VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &visible;
            vkCmdPipelineBarrier2(commands, &dependency);
        });

        if (freeBuffers_.empty()) {
            buffers_.push_back(buffer);
            return {static_cast<uint32_t>(buffers_.size() - 1)};
        }
        const uint32_t id = freeBuffers_.back();
        freeBuffers_.pop_back();
        buffers_[id] = buffer;
        return {id};
    }

    GpuAddress address(BufferHandle buffer) const override { return buffers_.at(buffer.id).address; }

    TextureHandle createDepthTarget(Extent2D size, uint32_t layers, uint32_t samples) override {
        return textures_.createDepthTarget(size, layers, samples);
    }

    TextureHandle createColorTarget(Extent2D size, Format format, uint32_t samples) override {
        return textures_.createColorTarget(size, toVulkan(format, swapchain_.format()), samples);
    }

    TextureHandle createTexture(const ImageData& image, const TextureDesc& desc) override {
        const Extent2D size = image.size;
        checkImage(image);
        const auto mips = desc.mipmaps ? static_cast<uint32_t>(std::bit_width(std::max(size.width, size.height))) : 1u;
        const TextureHandle handle = textures_.createColor(size, mips, desc.srgb);
        const VkImage target = textures_.get(handle).image;
        upload(image.rgba, [&](VkCommandBuffer commands, const Buffer& staging) {
            imageBarrier(commands, target, {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1}, kUndefined, kCopyTarget);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {size.width, size.height, 1};
            vkCmdCopyBufferToImage(commands, staging.handle, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            // Cada nível é a metade do anterior.
            const auto corner = [&](uint32_t mip) {
                return VkOffset3D{static_cast<int32_t>(std::max(size.width >> mip, 1u)),
                                  static_cast<int32_t>(std::max(size.height >> mip, 1u)), 1};
            };
            for (uint32_t mip = 1; mip < mips; ++mip) {
                imageBarrier(commands, target, {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 1, 0, 1}, kCopyTarget, kCopySource);
                VkImageBlit blit{};
                blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 1};
                blit.srcOffsets[1] = corner(mip - 1);
                blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1};
                blit.dstOffsets[1] = corner(mip);
                vkCmdBlitImage(commands, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            }
            if (mips > 1)
                imageBarrier(commands, target, {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips - 1, 0, 1}, kCopySource, kShaderRead);
            imageBarrier(commands, target, {VK_IMAGE_ASPECT_COLOR_BIT, mips - 1, 1, 0, 1}, kCopyTarget, kShaderRead);
        });
        return handle;
    }

    TextureHandle createTexture(const PackedImage& image) override {
        if (!context_.packedTextures) throw std::logic_error("a placa de vídeo não lê texturas comprimidas");
        std::vector<VkBufferImageCopy> regions(image.mips);
        VkDeviceSize total = 0;
        for (uint32_t mip = 0; mip < image.mips; ++mip) {
            const uint32_t width = std::max(image.size.width >> mip, 1u), height = std::max(image.size.height >> mip, 1u);
            regions[mip].bufferOffset = total;
            regions[mip].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1};
            regions[mip].imageExtent = {width, height, 1};
            total += VkDeviceSize{(width + 3) / 4} * ((height + 3) / 4) * 16;
        }
        if (image.size.empty() || image.mips == 0 || image.blocks.size() != total)
            throw std::invalid_argument("imagem comprimida com tamanho que não confere com os dados");
        const TextureHandle handle = textures_.createPacked(image.size, image.mips);
        const VkImage target = textures_.get(handle).image;
        upload(image.blocks, [&](VkCommandBuffer commands, const Buffer& staging) {
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, image.mips, 0, 1};
            imageBarrier(commands, target, all, kUndefined, kCopyTarget);
            vkCmdCopyBufferToImage(commands, staging.handle, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, image.mips, regions.data());
            imageBarrier(commands, target, all, kCopyTarget, kShaderRead);
        });
        return handle;
    }

    bool packedTextures() const override { return context_.packedTextures; }

    void destroy(PipelineHandle pipeline) override {
        if (!pipeline) return;
        VkPipeline& stored = pipelines_.at(pipeline.id - 1);
        garbage_.push_back({.lastFrame = frameNumber_, .buffer = {}, .texture = {}, .pipeline = stored});
        stored = VK_NULL_HANDLE; // o número não é reaproveitado: há poucos pipelines
    }

    void destroy(BufferHandle buffer) override {
        if (!buffer) return;
        garbage_.push_back({.lastFrame = frameNumber_, .buffer = buffers_.at(buffer.id), .texture = {}});
        buffers_[buffer.id] = {};
        freeBuffers_.push_back(buffer.id);
    }

    void destroy(TextureHandle texture) override {
        if (texture) garbage_.push_back({.lastFrame = frameNumber_, .buffer = {}, .texture = texture});
    }

    CommandList* beginFrame() override {
        if (outdated_) {
            if (!swapchain_.recreate(size_)) return nullptr;
            outdated_ = false;
        }
        Frame& frame = currentFrame();
        context_.checkWork(vkWaitForFences(context_.device, 1, &frame.finished, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        collectGarbage();

        const VkResult acquired = vkAcquireNextImageKHR(context_.device, swapchain_.handle(), UINT64_MAX,
                                                        frame.acquired, VK_NULL_HANDLE, &imageIndex_);
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
            outdated_ = true;
            return nullptr;
        }
        if (acquired == VK_SUBOPTIMAL_KHR) outdated_ = true; // ainda serve para este quadro
        else context_.checkWork(acquired, "vkAcquireNextImageKHR");

        // Só depois de garantir a imagem: senão a próxima espera nunca terminaria.
        check(vkResetFences(context_.device, 1, &frame.finished), "vkResetFences");
        check(vkResetCommandPool(context_.device, frame.pool, 0), "vkResetCommandPool");
        frame.transient.reset();

        beginCommands(frame.commands);
        commands_ = frame.commands;
        const VkDescriptorSet set = textures_.set();
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &set, 0, nullptr);

        // O primeiro uso da imagem espera o semáforo de aquisição, que libera este estágio.
        barrier(swapchain_.image(imageIndex_).image, VK_IMAGE_ASPECT_COLOR_BIT, kScreenAcquired, kColorTarget);
        return this;
    }

    void endFrame() override {
        submitUploads(false);
        const Frame& frame = currentFrame();
        const Swapchain::Image& image = swapchain_.image(imageIndex_);
        barrier(image.image, VK_IMAGE_ASPECT_COLOR_BIT, kColorTarget, kScreenPresent);
        check(vkEndCommandBuffer(commands_), "vkEndCommandBuffer");

        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = image.rendered;
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = commands_;

        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        context_.checkWork(vkQueueSubmit2(context_.queue, 1, &submit, frame.finished), "vkQueueSubmit2");

        const VkSwapchainKHR swapchain = swapchain_.handle();
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &image.rendered;
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain;
        present.pImageIndices = &imageIndex_;
        const VkResult presented = vkQueuePresentKHR(context_.queue, &present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) outdated_ = true;
        else context_.checkWork(presented, "vkQueuePresentKHR");

        commands_ = VK_NULL_HANDLE;
        ++frameNumber_;
    }

    void resize(Extent2D size) override {
        size_ = size;
        outdated_ = true;
    }
    void setVsync(bool on) override {
        swapchain_.setVsync(on);
        outdated_ = true;
    }

    void waitIdle() override { context_.checkWork(vkDeviceWaitIdle(context_.device), "vkDeviceWaitIdle"); }
    bool screenValues() const override { return context_.screenValues; }
    bool integratedGpu() const override {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(context_.gpu, &properties);
        return properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    }
    uint32_t validationErrors() const override { return context_.validationErrors.load(std::memory_order_relaxed); }

private:
    struct ImageUse {
        VkImageLayout layout;
        VkPipelineStageFlags2 stage;
        VkAccessFlags2 access;
    };
    static constexpr ImageUse kScreenAcquired{VK_IMAGE_LAYOUT_UNDEFINED,
                                              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE};
    static constexpr ImageUse kColorTarget{VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
                                            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    static constexpr ImageUse kScreenPresent{VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE,
                                             VK_ACCESS_2_NONE};
    static constexpr ImageUse kDepthTarget{
        VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    static constexpr ImageUse kShaderRead{VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                          VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};

    static constexpr ImageUse kUndefined{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    static constexpr ImageUse kCopyTarget{VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                                          VK_ACCESS_2_TRANSFER_WRITE_BIT};
    static constexpr ImageUse kCopySource{VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                                          VK_ACCESS_2_TRANSFER_READ_BIT};

    // ---- CommandList
    Extent2D screenSize() const override { return {swapchain_.extent().width, swapchain_.extent().height}; }
    Transient allocate(size_t size) override { return currentFrame().transient.allocate(size).memory; }

    void transition(TextureHandle handle, TextureState state) override {
        Texture& texture = textures_.get(handle);
        const ImageUse& next = state == TextureState::ColorTarget   ? kColorTarget
                               : state == TextureState::DepthTarget ? kDepthTarget
                                                                    : kShaderRead;
        barrier(texture.image, texture.aspect, {texture.layout, texture.stage, texture.access}, next);
        texture.layout = next.layout;
        texture.stage = next.stage;
        texture.access = next.access;
    }

    void updateBuffer(BufferHandle handle, size_t offset, std::span<const std::byte> data) override {
        const Buffer& buffer = buffers_.at(handle.id);
        if (data.empty() || offset % 4 != 0 || data.size() % 4 != 0 || offset + data.size() > buffer.size)
            throw std::invalid_argument("updateBuffer: fora do buffer");
        const TransientArena::Slice staging = currentFrame().transient.allocate(data.size());
        std::memcpy(staging.memory.data, data.data(), data.size());

        // Espera os desenhos do quadro anterior, e os deste esperam a cópia.
        VkMemoryBarrier2 order{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &order;
        order.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        order.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        order.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        order.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier2(commands_, &dependency);
        const VkBufferCopy region{staging.offset, offset, data.size()};
        vkCmdCopyBuffer(commands_, staging.buffer, buffer.handle, 1, &region);
        order.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        order.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        order.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        order.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        vkCmdPipelineBarrier2(commands_, &dependency);
    }

    void updateTexture(TextureHandle handle, uint32_t x, uint32_t y, const ImageData& image) override {
        checkImage(image);
        const Texture& texture = textures_.get(handle);
        const Extent2D size = image.size;
        if (x + size.width > texture.extent.width || y + size.height > texture.extent.height)
            throw std::invalid_argument("updateTexture: fora da textura");
        const TransientArena::Slice staging = currentFrame().transient.allocate(image.rgba.size());
        std::memcpy(staging.memory.data, image.rgba.data(), image.rgba.size());

        barrier(texture.image, texture.aspect, kShaderRead, kCopyTarget);
        VkBufferImageCopy region{};
        region.bufferOffset = staging.offset;
        region.imageSubresource = {texture.aspect, 0, 0, 1};
        region.imageOffset = {static_cast<int32_t>(x), static_cast<int32_t>(y), 0};
        region.imageExtent = {size.width, size.height, 1};
        vkCmdCopyBufferToImage(commands_, staging.buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &region);
        barrier(texture.image, texture.aspect, kCopyTarget, kShaderRead);
    }

    void beginPass(const PassDesc& desc) override {
        const Texture* target = desc.color ? &textures_.get(desc.color) : nullptr;
        const Texture* depthTarget = desc.depth ? &textures_.get(desc.depth) : nullptr;
        if (!desc.background && !depthTarget) throw std::invalid_argument("beginPass: passe sem destino");
        const VkRect2D area{{0, 0}, !desc.background ? depthTarget->extent
                                    : target         ? target->extent
                                                     : swapchain_.extent()};

        if (desc.keep || desc.keepDepth) { // espera o que o passe anterior desenhou aqui
            constexpr VkPipelineStageFlags2 kDepthStages =
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
            VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            if (desc.keep) {
                barrier.srcStageMask |= VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
                barrier.srcAccessMask |= VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.dstAccessMask |= VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
            }
            if (desc.keepDepth) {
                barrier.srcStageMask |= kDepthStages;
                barrier.srcAccessMask |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                barrier.dstAccessMask |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            }
            barrier.dstStageMask = barrier.srcStageMask;
            VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(commands_, &dependency);
        }
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        if (desc.background) {
            if (desc.values && (target || !context_.screenValues)) throw std::invalid_argument("beginPass: este destino só aceita luz");
            const Swapchain::Image& screen = swapchain_.image(imageIndex_);
            color.imageView = target ? target->attachments.at(0) : desc.values ? screen.values : screen.view;
            color.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
            color.loadOp = desc.keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            if (desc.resolve) {
                color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                color.resolveImageView = textures_.get(desc.resolve).attachments.at(0);
                color.resolveImageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
                color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // só a média interessa
            }
            color.clearValue.color = {{desc.background->r, desc.background->g, desc.background->b, desc.background->a}};
        }
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        if (depthTarget) depth.imageView = depthTarget->attachments.at(desc.depthLayer);
        depth.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
        depth.loadOp = desc.keepDepth ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {0.0f, 0}; // infinitamente longe

        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = area;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = desc.background ? 1u : 0u;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = depthTarget ? &depth : nullptr;
        vkCmdBeginRendering(commands_, &rendering);

        // Altura negativa inverte o Y do Vulkan, deixando-o para cima.
        const auto width = static_cast<float>(area.extent.width);
        const auto height = static_cast<float>(area.extent.height);
        const VkViewport viewport{0, height, width, -height, 0, 1};
        vkCmdSetViewport(commands_, 0, 1, &viewport);
        vkCmdSetScissor(commands_, 0, 1, &area);
        setMirrored(false);
    }

    void endPass() override { vkCmdEndRendering(commands_); }

    void setScissor(const Rect& area) override {
        const VkRect2D scissor{{static_cast<int32_t>(area.x), static_cast<int32_t>(area.y)},
                               {area.size.width, area.size.height}};
        vkCmdSetScissor(commands_, 0, 1, &scissor);
    }

    void setPipeline(PipelineHandle pipeline) override {
        vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.at(pipeline.id - 1));
    }

    void setIndexBuffer(BufferHandle buffer) override {
        vkCmdBindIndexBuffer(commands_, buffers_.at(buffer.id).handle, 0, VK_INDEX_TYPE_UINT32);
    }

    void setMirrored(bool mirrored) override { // com Y para cima (viewport invertido)
        vkCmdSetFrontFace(commands_, mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }

    void pushConstants(std::span<const std::byte> data) override {
        if (data.size() > kMaxPushConstants) throw std::invalid_argument("push constants grandes demais");
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_ALL_GRAPHICS, 0,
                           static_cast<uint32_t>(data.size()), data.data());
    }

    void draw(uint32_t vertexCount) override { vkCmdDraw(commands_, vertexCount, 1, 0, 0); }

    void drawIndexed(uint32_t indexCount, uint32_t instanceCount) override {
        vkCmdDrawIndexed(commands_, indexCount, instanceCount, 0, 0, 0);
    }

    // ---- auxiliares
    static void checkImage(const ImageData& image) {
        if (image.size.empty() || image.rgba.size() != size_t{image.size.width} * image.size.height * 4)
            throw std::invalid_argument("imagem com tamanho que não confere com os dados");
    }

    Frame& currentFrame() { return frames_[frameNumber_ % kFramesInFlight]; }

    // Chamado após esperar o quadro atual - kFramesInFlight: todos até ele já terminaram.
    void collectGarbage() {
        while (!garbage_.empty() && garbage_.front().lastFrame + kFramesInFlight <= frameNumber_) {
            destroyBuffer(context_, garbage_.front().buffer);
            vkDestroyPipeline(context_.device, garbage_.front().pipeline, nullptr);
            vkDestroyCommandPool(context_.device, garbage_.front().commands, nullptr);
            if (garbage_.front().texture) textures_.destroy(garbage_.front().texture);
            garbage_.pop_front();
        }
    }

    void barrier(VkImage image, VkImageAspectFlags aspect, const ImageUse& from, const ImageUse& to) {
        imageBarrier(commands_, image, {aspect, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}, from, to);
    }

    static void imageBarrier(VkCommandBuffer commands, VkImage image, const VkImageSubresourceRange& range,
                             const ImageUse& from, const ImageUse& to) {
        VkImageMemoryBarrier2 info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        info.srcStageMask = from.stage;
        info.srcAccessMask = from.access;
        info.dstStageMask = to.stage;
        info.dstAccessMask = to.access;
        info.oldLayout = from.layout;
        info.newLayout = to.layout;
        info.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        info.image = image;
        info.subresourceRange = range;
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &info;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    void createCommands(VkCommandPool& pool, VkCommandBuffer& commands) {
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        poolInfo.queueFamilyIndex = context_.queueFamily;
        check(vkCreateCommandPool(context_.device, &poolInfo, nullptr, &pool), "vkCreateCommandPool");

        VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        info.commandPool = pool;
        info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        info.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(context_.device, &info, &commands), "vkAllocateCommandBuffers");
    }

    void beginCommands(VkCommandBuffer commands) {
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    }

    // Grava uma cópia dos dados, que seguem em staging até a GPU terminar.
    template <class F>
    void upload(std::span<const std::byte> data, F&& record) {
        if (!uploads_.pool) {
            createCommands(uploads_.pool, uploads_.commands);
            beginCommands(uploads_.commands);
        }
        uploads_.staging.push_back(createStaging(data));
        uploads_.bytes += data.size();
        record(uploads_.commands, uploads_.staging.back());
        if (uploads_.bytes > kMostUploads) submitUploads(true); // muita coisa de uma vez, como ao abrir um jogo
    }

    // O que for enviado depois já vê os dados: há barreiras em cada cópia.
    void submitUploads(bool wait) {
        if (!uploads_.pool) return;
        check(vkEndCommandBuffer(uploads_.commands), "vkEndCommandBuffer");
        VkCommandBufferSubmitInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        info.commandBuffer = uploads_.commands;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &info;
        context_.checkWork(vkQueueSubmit2(context_.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2");
        if (wait) {
            context_.checkWork(vkQueueWaitIdle(context_.queue), "vkQueueWaitIdle");
            for (const Buffer& staging : uploads_.staging) destroyBuffer(context_, staging);
            vkDestroyCommandPool(context_.device, uploads_.pool, nullptr);
        } else { // a espera pelo quadro inclui o que foi enviado antes dele
            for (const Buffer& staging : uploads_.staging) garbage_.push_back({.lastFrame = frameNumber_, .buffer = staging, .texture = {}});
            garbage_.push_back({.lastFrame = frameNumber_, .buffer = {}, .texture = {}, .commands = uploads_.pool});
        }
        uploads_ = {};
    }

    Buffer createStaging(std::span<const std::byte> data) {
        const Buffer staging =
            vk::createBuffer(context_, data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryKind::Upload);
        std::memcpy(staging.mapped, data.data(), data.size());
        return staging;
    }

    Context context_;
    Swapchain swapchain_;
    Extent2D size_;
    bool outdated_ = true; // as imagens são criadas no primeiro quadro

    std::deque<Frame> frames_; // deque: Frame não pode ser movido
    uint64_t frameNumber_ = 0; // quadros já enviados à GPU
    uint32_t imageIndex_ = 0;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;

    TextureTable textures_;
    std::vector<Buffer> buffers_{1}; // posição 0 = inválida
    std::vector<uint32_t> freeBuffers_;
    std::deque<Garbage> garbage_;
    Uploads uploads_;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    std::vector<VkPipeline> pipelines_;
};

} // namespace
} // namespace vk

std::unique_ptr<Device> createVulkanDevice(const DeviceDesc& desc) { return std::make_unique<vk::VulkanDevice>(desc); }

} // namespace eng::rhi
