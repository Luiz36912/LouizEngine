#pragma once
#include <engine/rhi/device.h>

#include <cstddef>
#include <filesystem>
#include <vector>

// Passes que trabalham sobre a imagem pronta, cada um com seus próprios recursos.
namespace eng {

// Escurece cantos e frestas, onde a luz do ambiente chega menos. Trabalha com metade da
// resolução: o shader da cena recompõe as bordas.
class OcclusionPass {
public:
    OcclusionPass(rhi::Device& device, const std::filesystem::path& shaderDir);
    ~OcclusionPass();
    OcclusionPass(const OcclusionPass&) = delete;
    OcclusionPass& operator=(const OcclusionPass&) = delete;

    void resize(Extent2D screen);
    Extent2D size() const { return size_; }
    rhi::TextureHandle depth() const { return depth_; }   // a preencher antes de draw()
    rhi::TextureHandle result() const { return smooth_; } // 1 = livre, 0 = fechado
    void draw(rhi::CommandList& commands, rhi::GpuAddress frame);

private:
    void release();

    rhi::Device& device_;
    rhi::PipelineHandle gather_;
    rhi::PipelineHandle blur_;
    Extent2D size_{};
    rhi::TextureHandle depth_;
    rhi::TextureHandle rough_;
    rhi::TextureHandle smooth_;
};

// Da luz calculada para a cor na tela, com o brilho em volta do que é muito claro.
class FinishPass {
public:
    FinishPass(rhi::Device& device, const std::filesystem::path& shaderDir);
    ~FinishPass();
    FinishPass(const FinishPass&) = delete;
    FinishPass& operator=(const FinishPass&) = delete;

    void resize(Extent2D screen);
    // bloom 0 pula o cálculo do brilho. target vazio = tela.
    void draw(rhi::CommandList& commands, rhi::TextureHandle light, float exposure, float bloom, float brightness,
              rhi::TextureHandle target);

private:
    struct Level {
        Extent2D size;
        rhi::TextureHandle shrunk; // reduzida da anterior
        rhi::TextureHandle grown;  // somada com as menores; vazia na última
    };
    void release();

    rhi::Device& device_;
    rhi::PipelineHandle bright_;
    rhi::PipelineHandle shrink_;
    rhi::PipelineHandle grow_;
    rhi::PipelineHandle finish_;
    Extent2D screen_{};
    std::vector<Level> levels_;
};

} // namespace eng
