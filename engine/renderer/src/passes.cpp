#include "passes.h"

#include <engine/core/file.h>

#include <algorithm>
#include <cstdint>
#include <span>

namespace eng {
namespace {

constexpr size_t kBloomLevels = 6;

// Mesmos layouts em shaders/occlusion.slang e shaders/post.slang.
struct OcclusionPush {
    rhi::GpuAddress frame;
    uint32_t depth;
    uint32_t source;
    float width;
    float height;
};
struct PostPush {
    uint32_t source;
    uint32_t smaller;
    float texelX; // de um pixel de source (ou de smaller, ao ampliar)
    float texelY;
    float exposure;
    float bloom;
    float gamma;
};

template <class T>
void drawScreen(rhi::CommandList& commands, rhi::PipelineHandle pipeline, rhi::TextureHandle target, const T& push) {
    if (target) commands.transition(target, rhi::TextureState::ColorTarget);
    commands.beginPass({.background = rhi::Color{}, .color = target, .resolve = {}, .depth = {}});
    commands.setPipeline(pipeline);
    commands.pushConstants(std::as_bytes(std::span(&push, 1)));
    commands.draw(3);
    commands.endPass();
    if (target) commands.transition(target, rhi::TextureState::ShaderRead);
}

Extent2D half(Extent2D size) { return {std::max(size.width / 2, 1u), std::max(size.height / 2, 1u)}; }

rhi::PipelineHandle screenPipeline(rhi::Device& device, std::span<const std::byte> shader, const char* entry,
                                   rhi::Format format) {
    return device.createPipeline({.shader = shader, .fragmentEntry = entry, .depth = false, .format = format,
                                  .cullBack = false});
}

} // namespace

// ---- cantos e frestas

OcclusionPass::OcclusionPass(rhi::Device& device, const std::filesystem::path& shaderDir) : device_(device) {
    const auto shader = readFile(shaderDir / "occlusion.spv");
    gather_ = screenPipeline(device_, shader, "gatherMain", rhi::Format::Mask);
    blur_ = screenPipeline(device_, shader, "blurMain", rhi::Format::Mask);
}

OcclusionPass::~OcclusionPass() {
    release();
    device_.destroy(gather_);
    device_.destroy(blur_);
}

void OcclusionPass::release() {
    device_.destroy(depth_);
    device_.destroy(rough_);
    device_.destroy(smooth_);
    depth_ = rough_ = smooth_ = {};
}

void OcclusionPass::resize(Extent2D screen) {
    release();
    size_ = half(screen);
    depth_ = device_.createDepthTarget(size_);
    rough_ = device_.createColorTarget(size_, rhi::Format::Mask);
    smooth_ = device_.createColorTarget(size_, rhi::Format::Mask);
}

void OcclusionPass::draw(rhi::CommandList& commands, rhi::GpuAddress frame) {
    OcclusionPush push{frame, depth_.id, 0, static_cast<float>(size_.width), static_cast<float>(size_.height)};
    drawScreen(commands, gather_, rough_, push);
    push.source = rough_.id;
    drawScreen(commands, blur_, smooth_, push);
}

// ---- brilho e cor final

FinishPass::FinishPass(rhi::Device& device, const std::filesystem::path& shaderDir) : device_(device) {
    const auto shader = readFile(shaderDir / "post.spv");
    bright_ = screenPipeline(device_, shader, "brightMain", rhi::Format::Hdr);
    shrink_ = screenPipeline(device_, shader, "shrinkMain", rhi::Format::Hdr);
    grow_ = screenPipeline(device_, shader, "growMain", rhi::Format::Hdr);
    finish_ = screenPipeline(device_, shader, "finishMain", rhi::Format::Screen);
}

FinishPass::~FinishPass() {
    release();
    for (const rhi::PipelineHandle pipeline : {bright_, shrink_, grow_, finish_}) device_.destroy(pipeline);
}

void FinishPass::release() {
    for (const Level& level : levels_) {
        device_.destroy(level.shrunk);
        device_.destroy(level.grown);
    }
    levels_.clear();
}

void FinishPass::resize(Extent2D screen) {
    release();
    screen_ = screen;
}

void FinishPass::draw(rhi::CommandList& commands, rhi::TextureHandle light, float exposure, float bloom, float brightness,
                      rhi::TextureHandle target) {
    const float gamma = 1 / std::clamp(brightness, 0.5f, 1.5f);
    const auto push = [&](rhi::TextureHandle source, rhi::TextureHandle smaller, Extent2D texels) {
        return PostPush{source.id, smaller.id, 1.0f / static_cast<float>(texels.width),
                        1.0f / static_cast<float>(texels.height), exposure, bloom, gamma};
    };
    rhi::TextureHandle halo;
    if (bloom > 0) {
        if (levels_.empty()) { // só ocupa memória se for usado
            Extent2D size = half(screen_);
            while (levels_.size() < kBloomLevels && (levels_.empty() || std::min(size.width, size.height) >= 4)) {
                levels_.push_back({size, device_.createColorTarget(size, rhi::Format::Hdr), {}});
                size = half(size);
            }
            for (size_t i = 0; i + 1 < levels_.size(); ++i)
                levels_[i].grown = device_.createColorTarget(levels_[i].size, rhi::Format::Hdr);
        }
        drawScreen(commands, bright_, levels_[0].shrunk, push(light, {}, screen_));
        for (size_t i = 1; i < levels_.size(); ++i)
            drawScreen(commands, shrink_, levels_[i].shrunk, push(levels_[i - 1].shrunk, {}, levels_[i - 1].size));
        halo = levels_.back().shrunk;
        for (size_t i = levels_.size() - 1; i-- > 0;) {
            drawScreen(commands, grow_, levels_[i].grown, push(levels_[i].shrunk, halo, levels_[i + 1].size));
            halo = levels_[i].grown;
        }
    }
    drawScreen(commands, finish_, target, push(light, halo, half(screen_)));
}

} // namespace eng
