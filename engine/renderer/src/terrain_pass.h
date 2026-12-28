#pragma once
#include "culling.h"

#include <engine/renderer/terrain.h>
#include <engine/rhi/device.h>
#include <engine/terrain/lod.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <vector>

namespace eng {

// Desenha os terrenos e o capim deles. O chão é uma malha só, de 16 x 16 quadrados, repetida em pedaços que o
// shader ajusta às alturas; o capim nasce inteiro no shader.
class TerrainPass {
public:
    enum class Depth { Camera, Sun, Lamp, First };

    TerrainPass(rhi::Device& device, std::filesystem::path shaderDir);
    ~TerrainPass();
    TerrainPass(const TerrainPass&) = delete;
    TerrainPass& operator=(const TerrainPass&) = delete;

    void reset(uint32_t samples); // cria os pipelines de novo

    // Uma vez por quadro, fora de um passe: leva à GPU o que mudou e escolhe os pedaços. detail: em quadrados.
    void prepare(rhi::CommandList& commands, std::span<const TerrainBatch> batches, Vec3 eye, float detail);
    bool empty() const { return grounds_.empty(); }

    // Dentro de um passe. Devolvem quantos pedaços desenharam.
    uint32_t drawDepth(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, Depth kind, uint32_t matrix);
    uint32_t draw(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes);
    // amount: de 0 a 1, quanto capim.
    void drawGrass(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, Vec3 eye, float amount);

    // Sombra de lâmpadas, sempre com todo o detalhe: gather() para cada lâmpada; aim() e drawAimed(), para cada face.
    void gather(Vec3 lamp, float range); // negativo: nenhum pedaço
    uint32_t aim(const CullPlanes& planes, uint64_t& contents); // contents: resumo do que faz sombra ali
    void drawAimed(rhi::CommandList& commands, rhi::GpuAddress frame, uint32_t matrix);

    // Capturas: o terreno visto de um ponto para todos os lados, nas seis vistas a partir de firstView, com o detalhe
    // caindo com a distância. collect() para cada ponto, e um drawCollected() dentro do passe.
    void clearCollected() { collected_.clear(); }
    uint32_t collect(Vec3 eye, uint32_t firstView, float detail); // detail: 1 = pouco; 3 = para ser visto
    void drawCollected(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress captures);

private:
    struct Copy { // de um TerrainData, na GPU
        uint64_t revision = 0;
        rhi::BufferHandle heights;
        rhi::BufferHandle plants;
        rhi::TextureHandle normals;
        rhi::TextureHandle ground;
        bool edited = false; // texturas sem versões reduzidas, que podem mudar aos pedaços
        uint32_t idle = 0;   // quadros sem aparecer
    };
    struct GpuPatch { // mesmo layout em shaders/terrain.slang
        uint32_t x = 0;
        uint32_t z = 0;
        uint32_t level = 0;
        uint32_t fixed = 0;
    };
    struct Ground { // um terreno neste quadro
        const TerrainBatch* batch = nullptr;
        rhi::GpuAddress info = 0;
        size_t first = 0; // em patches_ e spheres_
        size_t count = 0;
    };
    struct Near { // um bloco ao alcance de uma lâmpada
        uint32_t ground = 0; // em grounds_
        GpuPatch patch;
    };

    void release(const Copy& copy);
    void update(rhi::CommandList& commands, const TerrainData& data, Copy& copy);
    void createTextures(const TerrainData& data, Copy& copy, bool mipmaps);
    uint32_t drawPatches(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, uint32_t matrix, bool shaded = false);
    void push(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress info, rhi::GpuAddress patches, uint32_t matrix,
              rhi::GpuAddress captures = 0) const;

    rhi::Device& device_;
    std::filesystem::path shaderDir_;
    rhi::BufferHandle indices_;
    rhi::PipelineHandle color_;
    rhi::PipelineHandle dull_; // para os que não refletem o que há em volta
    rhi::PipelineHandle grass_;
    rhi::PipelineHandle depth_[4]; // por Depth
    rhi::PipelineHandle capture_;
    std::map<const TerrainData*, Copy> copies_;

    // Refeitos a cada quadro.
    std::vector<Ground> grounds_;
    std::vector<GpuPatch> patches_;
    std::vector<Vec4> spheres_; // um por pedaço
    std::vector<TerrainPatch> chosen_;
    std::vector<uint32_t> visible_;
    std::vector<Near> near_;
    std::vector<Vec4> nearSpheres_;
    uint32_t aimed_ = 0; // os primeiros de visible_
    std::vector<Near> collected_;
};

} // namespace eng
