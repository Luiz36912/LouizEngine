#include "surroundings_pass.h"

#include <engine/core/file.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>

namespace eng {
namespace {

constexpr uint32_t kAcross = 8; // sondas por fileira da captura
constexpr Extent2D kCaptureSize{kAcross * 6 * SurroundingsPass::kProbeSide,
                                SurroundingsPass::kMaxProbes / kAcross * SurroundingsPass::kProbeSide};
constexpr uint32_t kLightTexels = 6; // por lado de cada sonda, fora a moldura de 1; shaders/surroundings.slangh
constexpr uint32_t kSightTexels = 22;
constexpr uint32_t kTilesX = LightProbes::kWidth * LightProbes::kHeight;
constexpr uint32_t kTilesY = LightProbes::kWidth * LightProbes::kLevels;

struct SurroundingsPush { // shaders/surroundings.slang
    rhi::GpuAddress frame = 0;
    rhi::GpuAddress updates = 0;
    uint32_t source = 0;
    uint32_t texels = 0;
    uint32_t side = 0;
    uint32_t level = 0;
};

CaptureFace viewIn(Extent2D whole, uint32_t x, uint32_t y, uint32_t side, uint32_t face) {
    const auto width = static_cast<float>(whole.width), height = static_cast<float>(whole.height);
    const float half = static_cast<float>(side) * 0.5f;
    CaptureFace view;
    view.face = face;
    view.scale = {static_cast<float>(side) / width, static_cast<float>(side) / height};
    view.offset = {(static_cast<float>(x) + half) / width * 2 - 1, 1 - (static_cast<float>(y) + half) / height * 2};
    return view;
}

void push(rhi::CommandList& commands, const SurroundingsPush& constants) {
    commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
}

} // namespace

SurroundingsPass::SurroundingsPass(rhi::Device& device, const std::filesystem::path& shaderDir, bool light, uint32_t panorama)
    : device_(device), panoramaSide_(panorama) {
    const auto shader = readFile(shaderDir / "surroundings.spv");
    const auto pipeline = [&](const char* vertex, const char* fragment, rhi::Blend blend) {
        return device_.createPipeline({.shader = shader, .vertexEntry = vertex, .fragmentEntry = fragment, .depth = false,
                                       .format = rhi::Format::Hdr, .blend = blend, .cullBack = false});
    };
    wideShadow_ = device_.createDepthTarget({kWideShadow, kWideShadow});
    if (light) {
        lightPipeline_ = pipeline("tileVertex", "lightFragment", rhi::Blend::Alpha);
        sightPipeline_ = pipeline("tileVertex", "sightFragment", rhi::Blend::Alpha);
        light_ = device_.createColorTarget({kTilesX * (kLightTexels + 2), kTilesY * (kLightTexels + 2)}, rhi::Format::Hdr);
        sight_ = device_.createColorTarget({kTilesX * (kSightTexels + 2), kTilesY * (kSightTexels + 2)}, rhi::Format::Hdr);
        capture_ = device_.createColorTarget(kCaptureSize, rhi::Format::Hdr);
        captureDepth_ = device_.createDepthTarget(kCaptureSize);
    }
    if (panorama > 0) {
        panoramaPipeline_ = pipeline("panoramaVertex", "panoramaFragment", rhi::Blend::None);
        shrinkPipeline_ = pipeline("panoramaVertex", "shrinkFragment", rhi::Blend::None);
        boundsPipeline_ = pipeline("panoramaVertex", "boundsFragment", rhi::Blend::None);
        joinPipeline_ = pipeline("panoramaVertex", "joinFragment", rhi::Blend::None);
        panoramaCapture_ = device_.createColorTarget({panorama * 3, panorama * 2}, rhi::Format::Hdr);
        panoramaDepth_ = device_.createDepthTarget({panorama * 3, panorama * 2});
        for (uint32_t size = panoramaSize(); size >= 16 && panorama_.size() < kPanoramaLevels; size /= 2)
            panorama_.push_back(device_.createColorTarget({size + 2, size + 2}, rhi::Format::Hdr));
        for (uint32_t size = panoramaSize(); size >= 8 && trace_.size() < kTraceLevels; size /= 2)
            trace_.push_back(device_.createColorTarget({size, size}, rhi::Format::Hdr));
    }
}

SurroundingsPass::~SurroundingsPass() {
    for (const rhi::PipelineHandle pipeline : {lightPipeline_, sightPipeline_, panoramaPipeline_, shrinkPipeline_, boundsPipeline_, joinPipeline_}) device_.destroy(pipeline);
    for (const rhi::TextureHandle texture : {light_, sight_, capture_, captureDepth_, wideShadow_, panoramaCapture_, panoramaDepth_})
        device_.destroy(texture);
    for (const rhi::TextureHandle texture : panorama_) device_.destroy(texture);
    for (const rhi::TextureHandle texture : trace_) device_.destroy(texture);
}

CaptureFace SurroundingsPass::probeFace(uint32_t probe, uint32_t face) {
    return viewIn(kCaptureSize, (probe % kAcross * 6 + face) * kProbeSide, probe / kAcross * kProbeSide, kProbeSide, face);
}

CaptureFace SurroundingsPass::panoramaFace(uint32_t face) { return viewIn({3, 2}, face % 3, face / 3, 1, face); }

void SurroundingsPass::update(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const Update> updates) {
    if (updates.empty()) return;
    const rhi::Transient memory = commands.allocate(updates.size_bytes());
    std::memcpy(memory.data, updates.data(), updates.size_bytes());
    const auto draw = [&](rhi::TextureHandle target, rhi::PipelineHandle pipeline, uint32_t texels) {
        commands.transition(target, rhi::TextureState::ColorTarget);
        commands.beginPass({.background = rhi::Color{0, 0, 0, 0}, .color = target, .resolve = {}, .depth = {}, .keep = !empty_});
        commands.setPipeline(pipeline);
        push(commands, {frame, memory.address, capture_.id, texels, kProbeSide, 0});
        commands.draw(static_cast<uint32_t>(updates.size()) * 6);
        commands.endPass();
        commands.transition(target, rhi::TextureState::ShaderRead);
    };
    draw(light_, lightPipeline_, kLightTexels);
    draw(sight_, sightPipeline_, kSightTexels);
    empty_ = false;
}

void SurroundingsPass::clear(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const uint32_t> slots) {
    updates_.clear();
    for (const uint32_t slot : slots) updates_.push_back({.tile = slot});
    update(commands, frame, updates_);
}

void SurroundingsPass::beginProbes(rhi::CommandList& commands) {
    commands.transition(capture_, rhi::TextureState::ColorTarget);
    commands.transition(captureDepth_, rhi::TextureState::DepthTarget);
    commands.beginPass({.background = rhi::Color{0, 0, 0, 0}, .color = capture_, .resolve = {}, .depth = captureDepth_});
}

void SurroundingsPass::endProbes(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const LightProbes::Turn> turns) {
    commands.endPass();
    commands.transition(capture_, rhi::TextureState::ShaderRead);
    updates_.clear();
    for (uint32_t i = 0; i < turns.size(); ++i) {
        const float reach = LightProbes::kSpacing[turns[i].slot / LightProbes::kPerLevel] * 1.9f; // passa da diagonal da grade
        updates_.push_back({turns[i].slot, turns[i].blend, reach, i});
    }
    update(commands, frame, updates_);
}

void SurroundingsPass::beginPanorama(rhi::CommandList& commands) {
    commands.transition(panoramaCapture_, rhi::TextureState::ColorTarget);
    commands.transition(panoramaDepth_, rhi::TextureState::DepthTarget);
    commands.beginPass({.background = rhi::Color{0, 0, 0, 0}, .color = panoramaCapture_, .resolve = {}, .depth = panoramaDepth_});
}

void SurroundingsPass::endPanorama(rhi::CommandList& commands, rhi::GpuAddress frame) {
    commands.endPass();
    commands.transition(panoramaCapture_, rhi::TextureState::ShaderRead);
    const auto draw = [&](rhi::TextureHandle target, rhi::PipelineHandle pipeline, rhi::TextureHandle source, uint32_t level, uint32_t turn) {
        commands.transition(target, rhi::TextureState::ColorTarget);
        commands.beginPass({.background = rhi::Color{}, .color = target, .resolve = {}, .depth = {}});
        commands.setPipeline(pipeline);
        push(commands, {frame, 0, source.id, panoramaSize() >> level, panoramaSide_, turn});
        commands.draw(3);
        commands.endPass();
        commands.transition(target, rhi::TextureState::ShaderRead);
    };
    for (uint32_t i = 0; i < panorama_.size(); ++i)
        draw(panorama_[i], i == 0 ? panoramaPipeline_ : shrinkPipeline_, i == 0 ? panoramaCapture_ : panorama_[i - 1], i, i);
    for (uint32_t i = 0; i < trace_.size(); ++i)
        draw(trace_[i], i == 0 ? boundsPipeline_ : joinPipeline_, i == 0 ? panorama_[0] : trace_[i - 1], i, i + 1);
}

} // namespace eng
