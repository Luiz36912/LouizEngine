#pragma once
#include <engine/assets/mesh.h>
#include <engine/assets/rig.h>
#include <engine/core/color.h>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace eng {

struct ModelPart {
    MeshData mesh; // com rig: antes de aplicar os ossos
    std::vector<SkinVertex> skin; // um por vértice, se o modelo tiver rig
    std::vector<uint32_t> shapeSlots; // as formas que mexem nesta malha, em Rig::shapes
    std::vector<ShapeVertex> shapes;  // por vértice, uma para cada uma delas
    Color8 color; // alfa abaixo de 255 = transparente
    float roughness = 0.8f;
    float metallic = 0;
    float glow = 0; // luz própria, multiplica a cor
    bool tinted = true; // recebe a cor escolhida na cena
    // Índices em ModelData::images.
    std::optional<size_t> image;
    std::optional<size_t> normalMap;
    std::optional<size_t> surfaceMap; // verde = aspereza, azul = metal
};

struct ModelData {
    std::vector<ModelPart> parts;
    std::vector<std::vector<std::byte>> images; // arquivos PNG ou JPEG como vieram
    std::optional<Rig> rig; // só em modelos com animações ou formas
};

// A malha de uma parte com as formas no peso do arquivo, antes de aplicar os ossos.
MeshData shapedMesh(const Rig& rig, const ModelPart& part);

// A malha de uma parte, como fica sem animação.
MeshData restMesh(const ModelData& model, const ModelPart& part);

// Lê um modelo glTF 2.0 binário (.glb), formato que Blender e outros exportam.
// Usa malhas de triângulos e materiais: cor, aspereza, metal, relevo, transparência por
// fator e luz própria sem textura; esqueletos (até 4 ossos por vértice), animações de
// posição, rotação e escala e formas mistas (morph targets), que só os scripts movem.
// Ignora luzes, câmeras e animações de formas.
// Se algum material se chamar "Tint", só ele recebe a cor escolhida na cena.
// Lança std::runtime_error se o arquivo for inválido ou usar compressão.
ModelData loadGlb(std::span<const std::byte> file);

} // namespace eng
