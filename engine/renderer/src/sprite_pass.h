#pragma once
#include "culling.h"

#include <engine/renderer/camera.h>
#include <engine/renderer/sprite.h>
#include <engine/rhi/device.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <vector>

namespace eng {

// Desenha as imagens e os mapas de blocos. A ordem é decidida por quem chama, junto com os outros transparentes.
class SpritePass {
public:
    SpritePass(rhi::Device& device, std::filesystem::path shaderDir);
    ~SpritePass();
    SpritePass(const SpritePass&) = delete;
    SpritePass& operator=(const SpritePass&) = delete;

    void reset(uint32_t samples); // cria o pipeline de novo
    rhi::PipelineHandle pipeline() const { return pipeline_; }

    struct Item { // à vista
        uint32_t sprite = 0;
        float depth = 0; // distância à câmera, já com a camada
    };
    // Uma vez por quadro: leva à GPU o que mudou e escolhe o que aparece.
    std::span<const Item> prepare(rhi::CommandList& commands, std::span<const SpriteDraw> sprites, const Camera& camera, const CullPlanes& planes);
    // Com o pipeline já escolhido. order: endereço de count índices de sprites.
    void draw(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress order, uint32_t count) const;

private:
    struct Copy {
        rhi::BufferHandle cells;
        uint32_t idle = 0; // quadros sem aparecer
    };

    rhi::Device& device_;
    std::filesystem::path shaderDir_;
    rhi::PipelineHandle pipeline_;
    std::map<uint64_t, Copy> copies_; // por TileGrid::revision
    rhi::GpuAddress sprites_ = 0;     // deste quadro
    std::vector<Item> items_;
};

} // namespace eng
