#include "sprite_pass.h"

#include <engine/core/file.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kIdleFrames = 120;  // até liberar a memória de um mapa que sumiu ou mudou
constexpr float kLayerGap = 0.02f;     // distância que separa uma camada da outra

// Mesmos layouts em shaders/sprites.slang.
struct GpuSprite {
    Vec3 position;
    uint32_t color;
    Quat rotation;
    float width;
    float height;
    uint32_t texture;
    float glow;
    float cellsX;
    float cellsY;
    uint32_t columns;
    uint32_t rows;
    uint32_t frame;
    uint32_t flags;
    rhi::GpuAddress tiles;
};
static_assert(sizeof(GpuSprite) == 80);

struct SpriteConstants {
    rhi::GpuAddress frame;
    rhi::GpuAddress sprites;
    rhi::GpuAddress order;
};
static_assert(sizeof(SpriteConstants) == 24);

} // namespace

SpritePass::SpritePass(rhi::Device& device, std::filesystem::path shaderDir) : device_(device), shaderDir_(std::move(shaderDir)) {}

SpritePass::~SpritePass() {
    device_.destroy(pipeline_);
    for (const auto& [revision, copy] : copies_) device_.destroy(copy.cells);
}

void SpritePass::reset(uint32_t samples) {
    device_.destroy(pipeline_);
    pipeline_ = device_.createPipeline({.shader = readFile(shaderDir_ / "sprites.spv"), .depthWrite = false, .format = rhi::Format::Hdr,
                                        .samples = samples, .blend = rhi::Blend::Premultiplied, .cullBack = false});
}

std::span<const SpritePass::Item> SpritePass::prepare(rhi::CommandList& commands, std::span<const SpriteDraw> sprites, const Camera& camera,
                                                      const CullPlanes& planes) {
    items_.clear();
    std::erase_if(copies_, [&](auto& entry) {
        if (++entry.second.idle < kIdleFrames) return false;
        device_.destroy(entry.second.cells);
        return true;
    });
    if (sprites.empty()) return items_;

    const Vec3 forward = camera.forward();
    const rhi::Transient memory = commands.allocate(sprites.size() * sizeof(GpuSprite));
    sprites_ = memory.address;
    for (size_t i = 0; i < sprites.size(); ++i) {
        const SpriteDraw& sprite = sprites[i];
        rhi::GpuAddress tiles = 0;
        if (!sprite.grid.cells.empty()) {
            if (static_cast<size_t>(sprite.repeatX) * static_cast<size_t>(sprite.repeatY) != sprite.grid.cells.size())
                throw std::invalid_argument("o mapa de blocos não tem o tamanho informado");
            Copy& copy = copies_[sprite.grid.revision];
            copy.idle = 0;
            if (!copy.cells) {
                std::vector<uint16_t> cells(sprite.grid.cells.begin(), sprite.grid.cells.end());
                if (cells.size() % 2 != 0) cells.push_back(0); // múltiplo de 4 bytes
                copy.cells = device_.createBuffer(std::as_bytes(std::span<const uint16_t>(cells)));
            }
            tiles = device_.address(copy.cells);
        }
        const float layer = static_cast<float>(sprite.layer) * kLayerGap;
        const Vec3 position = sprite.position - forward * layer;
        const GpuSprite gpu{position, sprite.color.packed(), sprite.rotation, sprite.width, sprite.height, sprite.texture, std::max(sprite.glow, 0.0f),
                            sprite.repeatX, sprite.repeatY, std::max(sprite.columns, 1u), std::max(sprite.rows, 1u), sprite.frame,
                            (sprite.flip ? 1u : 0u) | (sprite.smooth ? 2u : 0u) | (tiles ? 4u : 0u) | (sprite.additive ? 8u : 0u), tiles};
        std::memcpy(static_cast<std::byte*>(memory.data) + i * sizeof(GpuSprite), &gpu, sizeof(gpu));

        const Vec4 sphere = toVec4(position, length(Vec3{sprite.width, sprite.height, 0}) * 0.5f);
        uint32_t found = 0;
        if (sprite.color.a == 0 || cull(std::span(&sphere, 1), planes, &found) == 0) continue;
        items_.push_back({static_cast<uint32_t>(i), dot(position - camera.position, forward)});
    }
    return items_;
}

void SpritePass::draw(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress order, uint32_t count) const {
    const SpriteConstants constants{frame, sprites_, order};
    commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
    commands.draw(count * 6);
}

} // namespace eng
