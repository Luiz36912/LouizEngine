#include "check.h"

#include <engine/assets/glb.h>
#include <engine/core/bytes.h>
#include <engine/core/file.h>

#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace eng;

namespace {

// Confere que a frente de cada triângulo concorda com a normal dos vértices.
bool facesMatchNormals(const MeshData& mesh) {
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vec3 face = cross(mesh.vertices[mesh.indices[i + 1]].position - a.position,
                                mesh.vertices[mesh.indices[i + 2]].position - a.position);
        const auto part = [&](int shift) { return static_cast<float>(static_cast<int8_t>(a.normal >> shift)) / 127.0f; };
        if (length(face) > 1e-6f && dot(normalize(face), {part(0), part(8), part(16)}) < 0.5f) return false;
    }
    return true;
}

void cube() {
    const MeshData mesh = makeCube();
    CHECK(mesh.vertices.size() == 24 && mesh.indices.size() == 36);
    CHECK(facesMatchNormals(mesh));
    for (const Vertex& vertex : mesh.vertices) // nas laterais, o topo da textura fica em cima
        if ((vertex.normal >> 8 & 0xFF) == 0) CHECK(vertex.v == (vertex.position.y > 0 ? 0.0f : 1.0f));
}

void demoTree() {
    const auto file = readFile(std::filesystem::path(DEMO_ASSETS) / "models" / "tree.glb");
    const ModelData tree = loadGlb(file);
    CHECK(tree.parts.size() == 4 && tree.images.size() == 1);
    CHECK(tree.parts[0].image == 0u && !tree.parts[1].image);
    CHECK((tree.parts[0].color == Color8{}) && tree.parts[1].color.g > tree.parts[1].color.r);
    for (const ModelPart& part : tree.parts) CHECK(facesMatchNormals(part.mesh));
    const ModelData ball = loadGlb(readFile(std::filesystem::path(DEMO_ASSETS) / "models" / "ball.glb"));
    CHECK(ball.parts.size() == 2);
    for (const ModelPart& part : ball.parts) {
        CHECK(facesMatchNormals(part.mesh));
        CHECK(part.roughness == 0.3f && part.metallic == 0 && part.glow == 0 && part.color.a == 255);
    }

    // Arquivo danificado nunca pode derrubar o programa: ou carrega, ou lança.
    std::mt19937 random(3);
    for (int i = 0; i < 3000; ++i) {
        std::vector<std::byte> damaged = file;
        if (i % 3 == 0) damaged.resize(random() % damaged.size());
        else
            for (int k = 0; k < 4; ++k) damaged[random() % 3000] = static_cast<std::byte>(random());
        try {
            loadGlb(damaged);
        } catch (const std::runtime_error&) {
        }
    }
}

// Um triângulo com o material dado, em JSON.
ModelData withMaterial(const std::string& material) {
    std::string json = R"({"asset": {"version": "2.0"}, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "material": 0}]}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
        "bufferViews": [{"buffer": 0, "byteLength": 36}, {"buffer": 0, "byteLength": 4}],
        "images": [{"bufferView": 1}, {"bufferView": 1}], "textures": [{"source": 0}, {"source": 1}],
        "materials": [)" + material + "]}";
    while (json.size() % 4) json += ' ';
    ByteWriter out;
    for (const uint32_t value : {0x46546C67u, 2u, static_cast<uint32_t>(12 + 8 + json.size() + 8 + 36),
                                 static_cast<uint32_t>(json.size()), 0x4E4F534Au})
        out.u32(value);
    out.bytes(std::as_bytes(std::span(json)));
    out.u32(36);
    out.u32(0x004E4942);
    for (const float value : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) out.f32(value);
    return loadGlb(out.data());
}

void materials() {
    const ModelPart metal = withMaterial(R"({"pbrMetallicRoughness": {"roughnessFactor": 0.25,
        "metallicRoughnessTexture": {"index": 1}}, "normalTexture": {"index": 0}})").parts.at(0);
    CHECK(metal.metallic == 1 && metal.roughness == 0.25f); // ausente vale 1 no glTF
    CHECK(metal.surfaceMap == 1u && metal.normalMap == 0u && !metal.image);
    const ModelPart glass = withMaterial(
        R"({"alphaMode": "BLEND", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 0.5]}})").parts.at(0);
    CHECK(glass.color.a == 128);
    const ModelPart solid = withMaterial(R"({"pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 0.5]}})").parts.at(0);
    CHECK(solid.color.a == 255); // sem BLEND o alfa não vale
    const ModelPart lamp = withMaterial(R"({"emissiveFactor": [1, 0.5, 0],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 6}}})").parts.at(0);
    CHECK(lamp.glow == 6 && lamp.color.r == 255 && lamp.color.g == 188 && lamp.color.b == 0);
    bool refused = false;
    try {
        withMaterial(R"({"normalTexture": {"index": 9}})");
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
}

} // namespace

int main() {
    materials();
    cube();
    demoTree();
    return testResult();
}
