#pragma once
#include <engine/core/math.h>
#include <engine/renderer/camera.h>
#include <engine/renderer/sprite.h>
#include <engine/renderer/terrain.h>
#include <engine/assets/mesh.h>
#include <engine/core/color.h>
#include <engine/particles/emitter.h>
#include <engine/rhi/device.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace eng {

// Um objeto na cena; vai para a GPU como está (mesmo layout em shaders/frame.slangh).
// As texturas são TextureHandle::id; 0 = nenhuma.
struct Instance {
    Vec3 position;
    uint32_t color = 0xFFFFFFFF; // Color8::packed(); o alfa só vale na lista de transparentes
    Quat rotation;
    Vec3 scale{1, 1, 1};
    uint32_t texture = 0;
    uint32_t surface = packSurface(0.8f, 0); // e a pose, em Batch::bones
    float glow = 0;          // luz própria, multiplica a cor; negativa: a luz é a de View::studios[-glow - 1], e não a da cena
    uint16_t normalMap = 0;  // dados, sem sRGB
    uint16_t surfaceMap = 0; // idem; verde = aspereza, azul = metal
    uint32_t shift = 0;      // de packShift(): quanto as três imagens estão fora do lugar

    static constexpr uint32_t packSurface(float roughness, float metallic, uint32_t pose = 0) { // de 0 a 1
        return static_cast<uint32_t>(roughness * 255 + 0.5f) | static_cast<uint32_t>(metallic * 255 + 0.5f) << 8 | pose << 16;
    }
    // Para a direita e para baixo da imagem, em partes dela: de 0 até antes de 1.
    static constexpr uint32_t packShift(float x, float y) {
        return static_cast<uint32_t>(x * 65536) | static_cast<uint32_t>(y * 65536) << 16;
    }
};
static_assert(sizeof(Instance) == 64);

// A luz só de um objeto (mesmo layout em shaders/frame.slangh): cores da tela, de 0 a 1, e para onde cada luz aponta, com tamanho 1.
struct StudioLights {
    struct Light {
        Vec4 toward;
        Vec4 color;
    };
    Vec4 ambient;
    std::array<Light, 3> lights;
};
static_assert(sizeof(StudioLights) == 112);

struct MeshHandle {
    uint32_t id = 0; // 0 = inválido
};

inline constexpr size_t kMaxPoses = 65'536; // por modelo

struct Batch {
    MeshHandle mesh;
    std::span<const Instance> instances;
    // Só em malhas com ossos: boneCount matrizes por pose. Vários lotes podem usar o mesmo trecho.
    std::span<const Mat3x4> bones = {};
    uint32_t boneCount = 0;
    // Color8::packed() de cada osso em cada pose, como bones: a parte leva essa cor vezes a da imagem, sem luz nenhuma. 0 = iluminada como as outras.
    std::span<const uint32_t> paints = {}; // vazio = nenhuma parte pintada
    // Idem, uma cor que multiplica a da imagem, e a parte continua iluminada: branco = nada muda.
    std::span<const uint32_t> tints = {};
    // shapeCount por pose: o peso de cada forma do modelo. Só em malhas que têm formas.
    std::span<const float> weights = {};
    uint32_t shapeCount = 0;
    // Por pose: o mais longe da origem que a malha chega nela, antes da escala do objeto; 0 ou vazio = o que createMesh() recebeu.
    std::span<const float> reaches = {};
    bool mirrored = false; // todas as instâncias têm escala negativa: um ou três eixos invertidos
};

// Quantidade ilimitada na cena; só as kMaxLamps visíveis mais próximas iluminam, e cada pixel calcula apenas as
// que o alcançam. As que mais aparecem fazem sombra, até o limite de GraphicsOptions::lampShadows.
struct Lamp {
    Vec3 position;
    float range = 10;
    Vec3 color{1, 1, 1};     // linear, já multiplicada pela intensidade
    Vec3 direction{0, 0, -1}; // unitária
    float angle = 0;         // abertura do facho em radianos; 0 = todas as direções
    bool shadow = true;      // sem ela, ilumina também o que está atrás de paredes
    float clearance = 0;     // o que está mais perto que isto não faz sombra, como a própria luminária
    // Acima de 0, a luz dela já está na cor de quem tem luz própria (Instance::glow): não ilumina nada, e só tira dali a parte que os outros objetos, sem
    // luz própria, tapam. O número é quanto de luz chega ali por outros lados, na medida de color.
    float painted = 0;
    float size = 0; // raio da luz; 0 = sombra igual em toda parte
};
inline constexpr size_t kMaxLamps = 1024;

// As partículas de uma fonte. São desenhadas como os transparentes, pela distância do centro delas.
struct ParticleBatch {
    std::span<const Particle> particles;
    ParticleMotion motion;
    Sphere bounds;
    float size = 0.3f; // ao nascer; end*, no fim da vida
    float endSize = 0.3f;
    Color8 color; // o alfa é a opacidade
    Color8 endColor;
    float glow = 0;       // 0 = iluminada pela cena; a partir de 1, soma ao que está atrás, como fogo
    float stretch = 0;    // segundos de movimento que cada uma cobre; 0 = redonda
    uint32_t texture = 0; // TextureHandle::id; 0 = um disco macio
};

struct Sun {
    Vec3 direction{0.45f, 0.75f, 0.35f}; // aponta para o sol; não precisa ser unitária
    Vec3 color{0.85f, 0.80f, 0.70f};
};

struct Environment {
    Sun sun;
    Vec3 sky{0.20f, 0.44f, 0.86f};     // no alto
    Vec3 horizon{0.62f, 0.77f, 0.92f}; // e na névoa
    Vec3 ambientSky{0.30f, 0.36f, 0.46f}; // luz indireta vinda de cima
    Vec3 ambientGround{0.17f, 0.15f, 0.13f};
    float shadowDistance = 200;
    float fogDistance = 700; // aqui restam 5% da cor; 0 = sem névoa
    float indirect = 1; // quanto a luz que bate nas coisas ilumina as outras; 0 = a do ambiente chega igual em todo lugar
    float exposure = 1;
    float bloom = 0.6f;
};

// Escolha do jogador, conforme a GPU. Só muda o acabamento; sem indirectLight, lugares fechados ficam mais claros.
struct GraphicsOptions {
    bool smoothEdges = true;
    bool softShadows = true;
    bool ambientOcclusion = true; // escurece cantos e frestas
    bool bloom = true;            // brilho em volta do que passa do branco
    bool indirectLight = true;    // Environment::indirect
    uint32_t reflections = 1024;  // detalhe do que as superfícies lisas refletem; 0 = só o céu
    uint32_t shadowResolution = 3072; // por cascata
    uint32_t lampShadows = 48;        // múltiplo de 6: lâmpada para todos os lados gasta 6, facho gasta 1
    uint32_t lampShadowResolution = 512;
    float groundDetail = 128; // quadrados de um terreno até onde ele tem todo o detalhe; de 96 para cima
    float grass = 1;          // quantidade de capim, e até onde; 0 = nenhum
    float brightness = 1;     // de 0.5 a 1.5: clareia ou escurece a imagem pronta, mais nas partes escuras

    bool operator==(const GraphicsOptions&) const = default;
};
enum class Quality { Low, Medium, High };
GraphicsOptions graphicsOptions(Quality quality);
Quality suggestedQuality(const rhi::Device& device);

// Onde desenhar. Sem textura, na tela inteira.
struct RenderTarget {
    rhi::TextureHandle texture; // de createColorTarget(); fica pronta para uso em shaders
    Extent2D size;
};

struct View {
    Camera camera;
    Environment environment;
    std::span<const Batch> batches;
    std::span<const Batch> transparent; // em qualquer ordem; não fazem sombra
    std::span<const Lamp> lamps;
    std::span<const ParticleBatch> particles;
    std::span<const TerrainBatch> terrains;
    std::span<const SpriteDraw> sprites; // em qualquer ordem; não fazem sombra
    std::span<const StudioLights> studios; // as de Instance::glow
    float time = 0; // segundos, para o que se mexe sozinho, como o capim
    uint32_t scene = 0; // outro número = outro lugar: a luz indireta recomeça do zero
    RenderTarget target;
};

struct RenderStats {
    uint32_t instances = 0;
    uint32_t visible = 0;     // desenhadas na tela
    uint32_t patches = 0;     // pedaços de terreno desenhados na tela
    uint32_t shadowDraws = 0; // desenhadas nos mapas de sombra, do sol e das lâmpadas; o que não mudou não conta
    uint32_t lamps = 0;       // que iluminam algo à vista
    uint32_t particles = 0;   // nas fontes à vista
    uint32_t sprites = 0;     // imagens e mapas de blocos à vista
};

class Renderer {
public:
    // O device deve viver mais que o renderer.
    Renderer(rhi::Device& device, const std::filesystem::path& shaderDir, const GraphicsOptions& options = {});
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void setOptions(const GraphicsOptions& options); // a qualquer momento fora de render()
    const GraphicsOptions& options() const;

    MeshHandle createMesh(const MeshData& data);
    // Malha com ossos. reach: o mais longe que ela chega da origem em cada eixo, em qualquer pose.
    // slots e shapes: ModelPart::shapeSlots e ModelPart::shapes.
    MeshHandle createMesh(const MeshData& data, std::span<const SkinVertex> skin, Vec3 reach, std::span<const uint32_t> slots = {},
                          std::span<const ShapeVertex> shapes = {});
    void destroyMesh(MeshHandle mesh); // o número pode servir a outra depois

    // Grava a cena completa; chame entre beginFrame() e endFrame().
    RenderStats render(rhi::CommandList& commands, const View& view);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
