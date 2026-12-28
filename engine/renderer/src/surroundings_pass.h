#pragma once
#include "light_probes.h"

#include <engine/core/math.h>
#include <engine/rhi/device.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// Uma vista de captura; mesmo layout em shaders/frame.slangh.
struct CaptureFace {
    Vec3 center;
    uint32_t face = 0;
    std::array<float, 2> scale{};
    std::array<float, 2> offset{};
    rhi::GpuAddress lamps = 0;
    uint32_t lampCount = 0;
    uint32_t sharp = 0;
};
static_assert(sizeof(CaptureFace) == 48);

// O que cerca a câmera: a luz indireta, em LightProbes, e um panorama para os reflexos. Os dois nascem da cena
// desenhada para todos os lados a partir de um ponto, em imagens pequenas. Quem desenha a cena é o Renderer.
class SurroundingsPass {
public:
    static constexpr uint32_t kProbeSide = 16; // pixels de cada face
    static constexpr uint32_t kMaxProbes = 128; // por vez
    static constexpr uint32_t kViewShift = 22; // em uma lista de capturas: o objeto embaixo, a vista em cima
    static constexpr uint32_t kPanoramaLevels = 6;
    static constexpr uint32_t kTraceLevels = 9;
    static constexpr uint32_t kWideShadow = 1024;
    static constexpr float kSmooth = 0.65f; // aspereza a partir da qual nada se reflete com forma; shaders/lighting.slangh

    // panorama: lado de cada face; 0 = sem reflexos.
    SurroundingsPass(rhi::Device& device, const std::filesystem::path& shaderDir, bool light, uint32_t panorama);
    ~SurroundingsPass();
    SurroundingsPass(const SurroundingsPass&) = delete;
    SurroundingsPass& operator=(const SurroundingsPass&) = delete;

    bool hasLight() const { return static_cast<bool>(light_); }
    bool hasPanorama() const { return static_cast<bool>(panoramaCapture_); }
    rhi::TextureHandle light() const { return light_; }
    rhi::TextureHandle sight() const { return sight_; }
    rhi::TextureHandle wideShadow() const { return wideShadow_; }
    std::span<const rhi::TextureHandle> panorama() const { return panorama_; }
    std::span<const rhi::TextureHandle> trace() const { return trace_; }
    uint32_t panoramaSize() const { return panoramaSide_ * 2; }

    // As vistas de uma captura, seis por ponto; center, lamps, lampCount e sharp ficam para quem chama.
    static CaptureFace probeFace(uint32_t probe, uint32_t face);
    static CaptureFace panoramaFace(uint32_t face);

    // Fora de um passe. As sondas esvaziadas primeiro; depois, para cada captura, begin*(), os desenhos e end*().
    void clear(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const uint32_t> slots);
    void beginProbes(rhi::CommandList& commands);
    void endProbes(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const LightProbes::Turn> turns);
    void beginPanorama(rhi::CommandList& commands);
    void endPanorama(rhi::CommandList& commands, rhi::GpuAddress frame);

private:
    struct Update { // mesmo layout em shaders/surroundings.slang
        uint32_t tile = 0;
        float blend = 1;
        float reach = 0;
        uint32_t view = UINT32_MAX;
    };
    void update(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const Update> updates);

    rhi::Device& device_;
    uint32_t panoramaSide_ = 0;
    rhi::PipelineHandle lightPipeline_;
    rhi::PipelineHandle sightPipeline_;
    rhi::PipelineHandle panoramaPipeline_;
    rhi::PipelineHandle shrinkPipeline_;
    rhi::PipelineHandle boundsPipeline_;
    rhi::PipelineHandle joinPipeline_;
    rhi::TextureHandle light_;
    rhi::TextureHandle sight_;
    rhi::TextureHandle capture_;
    rhi::TextureHandle captureDepth_;
    rhi::TextureHandle wideShadow_;
    rhi::TextureHandle panoramaCapture_;
    rhi::TextureHandle panoramaDepth_;
    std::vector<rhi::TextureHandle> panorama_; // do mais nítido ao mais borrado
    std::vector<rhi::TextureHandle> trace_;    // proximidades, do mais fino ao mais largo
    std::vector<Update> updates_;
    bool empty_ = true; // light_ e sight_ ainda não receberam nada
};

} // namespace eng
