#include <engine/renderer/renderer.h>

#include "cascades.h"
#include "culling.h"
#include "lamp_grid.h"
#include "lamp_shadows.h"
#include "light_probes.h"
#include "passes.h"
#include "sprite_pass.h"
#include "surroundings_pass.h"
#include "terrain_pass.h"

#include <engine/core/file.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

// Mesmos layouts em shaders/frame.slangh e scene.slangh.
struct GpuLamp {
    Vec3 position;
    float range;
    Vec3 color;
    float coneScale; // intensidade no facho = cosseno * coneScale + coneOffset, de 0 a 1
    Vec3 direction;
    float coneOffset;
    uint32_t shadowLayer; // a primeira, mais 1; 0 = sem sombra
    uint32_t shadowFaces; // 1 ou 6
    float shadowStrength;
    float shadowTexel; // tamanho a cada unidade de distância
    uint32_t sceneryLayer; // só nas pintadas: idem shadowLayer, com o cenário
    float painted; // Lamp::painted
    float size; // Lamp::size
    uint32_t reserved;
};
static_assert(sizeof(GpuLamp) == 80);

struct FrameData {
    Mat4 viewProjection;
    Mat4 shadowViewProjection[kSunMaps];
    float cascadeFar[kCascadeCount];
    float cascadeTexel[kCascadeCount];
    Vec4 eye; // w = plano próximo
    Vec4 forward;
    Vec4 right; // até a borda da tela, à distância 1
    Vec4 up;
    Vec4 toSun;
    Vec4 sunColor;
    Vec4 ambientSky;
    Vec4 ambientGround;
    Vec4 sky;
    Vec4 horizon; // w = densidade da névoa
    float cellsPerPixelX;
    float cellsPerPixelY;
    uint32_t shadowMap;
    float shadowTexelUv;
    uint32_t softShadows;
    uint32_t occlusion; // 0 = não calculada
    uint32_t occlusionDepth;
    uint32_t lampCount; // 0 = os endereços abaixo não valem
    rhi::GpuAddress lamps;
    rhi::GpuAddress lampCells;
    rhi::GpuAddress lampEntries;
    rhi::GpuAddress lampShadowViewProjection; // uma por camada
    uint32_t lampShadowMap;
    float lampShadowTexelUv;
    float time;
    float focus; // Camera::focus
    std::array<LightProbes::Level, LightProbes::kLevels> probeLevels;
    Vec3 panoramaCenter;
    float indirect;
    uint32_t probeLight;
    uint32_t probeSight;
    uint32_t wideShadowMap;
    float wideTexel;
    uint32_t panorama[SurroundingsPass::kPanoramaLevels];
    uint32_t panoramaCount;
    uint32_t panoramaSize;
    uint32_t trace[SurroundingsPass::kTraceLevels];
    uint32_t traceCount;
    rhi::GpuAddress studios;
    uint32_t paintedLamps; // quantas pintadas fazem sombra; 0 = nenhuma
    uint32_t reserved[3];
};
static_assert(sizeof(FrameData) == 6 * 64 + 12 * 16 + 32 + 32 + 16 + 96 + 16 + 48 + 16);

struct PushConstants {
    rhi::GpuAddress frame;
    rhi::GpuAddress vertices;
    rhi::GpuAddress instances;
    rhi::GpuAddress visible;
    uint32_t matrix; // só no shader de profundidade: cascata, kSunMaps = câmera ou, daí em diante, camada das lâmpadas
    uint32_t boneCount = 0; // por pose; 0 = malha sem ossos
    rhi::GpuAddress skin = 0;
    rhi::GpuAddress bones = 0;
    rhi::GpuAddress captures = 0;
    rhi::GpuAddress paints = 0; // idem bones; só com colored
    uint32_t colored = 0;       // 1 = há paints; 2 = há tints
    uint32_t shapeCounts = 0;   // formas que mexem na malha e, nos 16 bits de cima, quantas o modelo tem
    rhi::GpuAddress shapes = 0; // só com shapeCounts, assim como weights
    rhi::GpuAddress weights = 0;
    rhi::GpuAddress tints = 0;
};
static_assert(sizeof(PushConstants) <= rhi::kMaxPushConstants);

// Mesmo layout em shaders/particles.slang.
struct ParticleConstants {
    rhi::GpuAddress frame;
    rhi::GpuAddress particles;
    Vec3 acceleration;
    float drag;
    float size;
    float endSize;
    uint32_t color;
    uint32_t endColor;
    float glow;
    float stretch;
    uint32_t texture;
    uint32_t padding = 0;
};
static_assert(sizeof(ParticleConstants) == 64);

constexpr auto kCapturePause = std::chrono::milliseconds(15); // até 60 vezes por segundo, qualquer que seja o ritmo da tela
constexpr uint32_t kSteadyProbes = 16;              // por vez, depois que a luz se acertou
constexpr uint32_t kCaptureTriangles = 800'000;     // por vez, a menos que um ponto só passe disso; e depois que se acertou:
constexpr uint32_t kSteadyTriangles = 250'000;
constexpr float kSmallest = 0.09f;                  // raio sobre distância do menor objeto que conta para um ponto
constexpr size_t kCaptureTests = 200'000;           // idem, em objetos examinados
constexpr float kWideRadius = 90;                   // cobre a grade larga de LightProbes
constexpr size_t kCaptureLamps = 12;                // por ponto
constexpr float kLargestMover = 4;                  // raio; o que passa disso não conta para escolher as lâmpadas pintadas

bool isSmooth(const Instance& instance) {
    return instance.surfaceMap != 0 || static_cast<float>(instance.surface & 0xFF) < SurroundingsPass::kSmooth * 255;
}

template <class T>
rhi::GpuAddress uploadSpan(rhi::CommandList& commands, std::span<const T> data) {
    if (data.empty()) return 0;
    const rhi::Transient memory = commands.allocate(data.size_bytes());
    std::memcpy(memory.data, data.data(), data.size_bytes());
    return memory.address;
}

} // namespace

GraphicsOptions graphicsOptions(Quality quality) {
    switch (quality) {
    case Quality::Low:
        return {.smoothEdges = false, .softShadows = false, .ambientOcclusion = false, .bloom = false,
                .indirectLight = false, .reflections = 0, .shadowResolution = 1024, .lampShadows = 12, .lampShadowResolution = 256, .groundDetail = 96, .grass = 0.35f};
    case Quality::Medium: return {.ambientOcclusion = false, .reflections = 256, .shadowResolution = 2048, .lampShadows = 24, .grass = 0.7f};
    case Quality::High: break;
    }
    return {};
}

Quality suggestedQuality(const rhi::Device& device) { return device.integratedGpu() ? Quality::Low : Quality::High; }

struct Renderer::Impl {
    struct Mesh {
        rhi::BufferHandle vertexBuffer;
        rhi::GpuAddress vertices = 0;
        rhi::BufferHandle skinBuffer; // só em malhas com ossos
        rhi::GpuAddress skin = 0;
        rhi::BufferHandle shapeBuffer; // só em malhas com formas: qual é cada uma e, por vértice, quanto elas mudam nele
        rhi::GpuAddress shapes = 0;
        uint32_t shapeCount = 0;
        rhi::BufferHandle indices;
        uint32_t indexCount = 0;
        Vec3 bounds; // meia extensão
    };
    struct UploadedBatch {
        const Mesh* mesh = nullptr;
        rhi::GpuAddress instances = 0;
        rhi::GpuAddress bones = 0;
        uint32_t boneCount = 0;
        rhi::GpuAddress paints = 0;
        rhi::GpuAddress tints = 0;
        rhi::GpuAddress weights = 0;
        std::span<const Vec4> spheres;
        const Batch* source = nullptr;
        bool smooth = false; // algum reflete o que há em volta
    };
    struct Visible { // em um UploadedBatch
        rhi::GpuAddress indices = 0;
        uint32_t count = 0;
        uint32_t smooth = 0; // quantos, no fim da lista, refletem o que há em volta
    };
    enum class Part { All, Dull, Smooth };
    struct Caster { // objeto ao alcance de uma lâmpada
        uint32_t batch = 0;
        uint32_t index = 0;
        uint64_t summary = 0; // muda se a sombra dele mudar
    };
    struct Captured { // um objeto em uma vista de captura
        uint32_t batch = 0;
        uint32_t packed = 0; // SurroundingsPass::kViewShift
    };
    static constexpr uint32_t kParticles = UINT32_MAX;
    static constexpr uint32_t kSprites = UINT32_MAX - 1;
    struct SortedInstance {
        float depth = 0;
        uint32_t batch = 0; // em glass, ou kParticles ou kSprites
        uint32_t index = 0; // em View::particles ou View::sprites, se for o caso
    };

    Impl(rhi::Device& gpu, const std::filesystem::path& shaders, const GraphicsOptions& chosen)
        : device(gpu), shaderDir(shaders), terrain(gpu, shaders), sprites(gpu, shaders), finish(gpu, shaders) {
        apply(chosen);
    }

    ~Impl() {
        for (const Mesh& mesh : meshes) {
            device.destroy(mesh.vertexBuffer);
            device.destroy(mesh.skinBuffer);
            device.destroy(mesh.shapeBuffer);
            device.destroy(mesh.indices);
        }
        releaseTargets();
        releasePipelines();
        device.destroy(shadowMap);
        device.destroy(lampShadowMap);
    }

    // ---- recursos
    void apply(const GraphicsOptions& chosen) {
        if (chosen.shadowResolution == 0) throw std::invalid_argument("resolução de sombra inválida");
        if (chosen.lampShadows % LampShadows::kFaces != 0 || chosen.lampShadowResolution <= 4 * LampShadows::kMargin)
            throw std::invalid_argument("sombra de lâmpadas inválida");
        options = chosen;
        samples = options.smoothEdges ? rhi::kSmoothSamples : 1;
        releasePipelines();
        const auto scene = readFile(shaderDir / "scene.spv");
        const auto sky = readFile(shaderDir / "sky.spv");
        const auto depthOnly = readFile(shaderDir / "depth.spv");
        const auto particles = readFile(shaderDir / "particles.spv");
        const auto capture = readFile(shaderDir / "capture.spv");
        opaquePipeline = device.createPipeline({.shader = scene, .format = rhi::Format::Hdr, .samples = samples});
        dullPipeline = device.createPipeline({.shader = scene, .fragmentEntry = "dullMain", .format = rhi::Format::Hdr, .samples = samples});
        glassPipeline = device.createPipeline({.shader = scene, .fragmentEntry = "glassMain", .depthWrite = false, .format = rhi::Format::Hdr,
                                               .samples = samples, .blend = rhi::Blend::Premultiplied});
        particlePipeline = device.createPipeline({.shader = particles, .depthWrite = false, .format = rhi::Format::Hdr,
                                                  .samples = samples, .blend = rhi::Blend::Premultiplied, .cullBack = false});
        skyPipeline = device.createPipeline({.shader = sky, .depthWrite = false, .format = rhi::Format::Hdr,
                                             .samples = samples, .cullBack = false});
        depthPipeline = device.createPipeline({.shader = depthOnly, .fragmentEntry = nullptr});
        // Um pouco atrás do lugar certo: a cor, desenhada depois, nunca perde para a própria superfície.
        firstPipeline = device.createPipeline({.shader = depthOnly, .fragmentEntry = nullptr, .samples = samples, .depthBias = -8,
                                               .depthBiasSlope = -0.5f});
        shadowPipeline = device.createPipeline(
            {.shader = depthOnly, .fragmentEntry = nullptr, .depthClamp = true, .depthBiasSlope = -1.5f});
        lampShadowPipeline = device.createPipeline({.shader = depthOnly, .fragmentEntry = nullptr, .depthBiasSlope = -1.5f});
        capturePipeline = device.createPipeline({.shader = capture, .format = rhi::Format::Hdr, .cullBack = false});

        terrain.reset(samples);
        sprites.reset(samples);

        device.destroy(shadowMap);
        shadowMap = device.createDepthTarget({options.shadowResolution, options.shadowResolution}, kCascadeCount);
        device.destroy(lampShadowMap);
        lampShadowMap = {};
        if (options.lampShadows > 0)
            lampShadowMap = device.createDepthTarget({options.lampShadowResolution, options.lampShadowResolution}, options.lampShadows);
        lampShadows.reset(options.lampShadows, options.lampShadowResolution);
        if (options.ambientOcclusion && !occlusion) occlusion.emplace(device, shaderDir);
        else if (!options.ambientOcclusion) occlusion.reset();
        surroundings.reset();
        if (options.indirectLight || options.reflections > 0)
            surroundings.emplace(device, shaderDir, options.indirectLight, options.reflections);
        probes.forget();
        panoramaReady = false;
        releaseTargets(); // refeitos no próximo quadro
    }

    void releasePipelines() {
        for (const rhi::PipelineHandle pipeline :
             {opaquePipeline, dullPipeline, glassPipeline, particlePipeline, skyPipeline, depthPipeline, shadowPipeline, lampShadowPipeline,
              capturePipeline, firstPipeline})
            device.destroy(pipeline);
        opaquePipeline = dullPipeline = glassPipeline = particlePipeline = skyPipeline = depthPipeline = shadowPipeline = lampShadowPipeline = capturePipeline = firstPipeline = {};
    }

    void releaseTargets() {
        for (const rhi::TextureHandle texture : {light, lightSamples, depth}) device.destroy(texture);
        light = lightSamples = depth = {};
        targetSize = {};
    }

    void resize(Extent2D size) {
        if (size == targetSize) return;
        releaseTargets();
        light = device.createColorTarget(size, rhi::Format::Hdr);
        if (samples > 1) lightSamples = device.createColorTarget(size, rhi::Format::Hdr, samples);
        depth = device.createDepthTarget(size, 1, samples);
        if (occlusion) occlusion->resize(size);
        finish.resize(size);
        targetSize = size;
    }

    // ---- um quadro
    RenderStats render(rhi::CommandList& commands, const View& view) {
        const Extent2D screen = view.target.texture ? view.target.size : commands.screenSize();
        resize(screen);
        const float aspect = static_cast<float>(screen.width) / static_cast<float>(screen.height);
        FrameData frame = describe(view, screen, aspect);
        RenderStats stats;
        stats.lamps = uploadLamps(commands, view, aspect, frame);
        if (!view.studios.empty()) frame.studios = uploadSpan(commands, view.studios);

        terrain.prepare(commands, view.terrains, view.camera.watched(), options.groundDetail);

        opaque.clear();
        glass.clear();
        spheres.clear();
        sent.clear();
        size_t total = 0;
        for (const std::span<const Batch> list : {view.batches, view.transparent})
            for (const Batch& batch : list) total += batch.instances.size();
        spheres.reserve(total); // os lotes guardam trechos desta lista: não pode mudar de lugar
        upload(commands, view.batches, opaque);
        upload(commands, view.transparent, glass);
        stats.instances = static_cast<uint32_t>(spheres.size());

        const Capturing capturing = prepareSurroundings(view, frame);
        const rhi::Transient frameMemory = commands.allocate(sizeof(frame));
        std::memcpy(frameMemory.data, &frame, sizeof(frame));
        const rhi::GpuAddress address = frameMemory.address;

        commands.transition(shadowMap, rhi::TextureState::DepthTarget);
        for (uint32_t i = 0; i < kCascadeCount; ++i) {
            const CullPlanes sunPlanes = shadowPlanes(frame.shadowViewProjection[i]);
            stats.shadowDraws += select(commands, sunPlanes);
            commands.beginPass({.background = {}, .color = {}, .resolve = {}, .depth = shadowMap, .depthLayer = i});
            commands.setPipeline(shadowPipeline);
            drawVisible(commands, address, i);
            terrain.drawDepth(commands, address, sunPlanes, TerrainPass::Depth::Sun, i);
            commands.endPass();
        }
        commands.transition(shadowMap, rhi::TextureState::ShaderRead);
        stats.shadowDraws += drawLampShadows(commands, address, view.lamps);
        if (surroundings) drawSurroundings(commands, address, view, frame, capturing);

        const CullPlanes planes = cameraPlanes(frame.viewProjection);
        stats.visible = select(commands, planes);
        if (occlusion) {
            commands.transition(occlusion->depth(), rhi::TextureState::DepthTarget);
            commands.beginPass({.background = {}, .color = {}, .resolve = {}, .depth = occlusion->depth()});
            commands.setPipeline(depthPipeline);
            drawVisible(commands, address, kSunMaps);
            terrain.drawDepth(commands, address, planes, TerrainPass::Depth::Camera, kSunMaps);
            commands.endPass();
            commands.transition(occlusion->depth(), rhi::TextureState::ShaderRead);
            occlusion->draw(commands, address);
        }

        shownSprites = sprites.prepare(commands, view.sprites, view.camera, planes);
        stats.sprites = static_cast<uint32_t>(shownSprites.size());

        // Primeiro só a profundidade: assim, a luz não é calculada no que vai ficar escondido.
        commands.transition(depth, rhi::TextureState::DepthTarget);
        commands.beginPass({.background = {}, .color = {}, .resolve = {}, .depth = depth});
        commands.setPipeline(firstPipeline);
        drawVisible(commands, address, kSunMaps);
        terrain.drawDepth(commands, address, planes, TerrainPass::Depth::First, kSunMaps);
        commands.endPass();
        commands.transition(light, rhi::TextureState::ColorTarget);
        if (lightSamples) commands.transition(lightSamples, rhi::TextureState::ColorTarget);
        commands.beginPass({.background = rhi::Color{0, 0, 0, 1},
                            .color = lightSamples ? lightSamples : light,
                            .resolve = lightSamples ? light : rhi::TextureHandle{},
                            .depth = depth,
                            .keepDepth = true});
        commands.setPipeline(dullPipeline);
        drawVisible(commands, address, 0, Part::Dull);
        commands.setPipeline(opaquePipeline);
        drawVisible(commands, address, 0, Part::Smooth);
        stats.patches = terrain.draw(commands, address, planes);
        terrain.drawGrass(commands, address, planes, view.camera.watched(), options.grass);
        commands.setPipeline(skyPipeline); // depois dos objetos: só pinta o que sobrou
        push(commands, {address, 0, 0, 0, 0});
        commands.draw(3);
        drawTransparent(commands, address, planes, view, stats);
        commands.endPass();
        commands.transition(light, rhi::TextureState::ShaderRead);

        finish.draw(commands, light, std::max(view.environment.exposure, 0.0f),
                    options.bloom ? std::max(view.environment.bloom, 0.0f) : 0.0f, options.brightness, view.target.texture);
        return stats;
    }

    FrameData describe(const View& view, Extent2D screen, float aspect) const {
        const Camera& camera = view.camera;
        const Environment& environment = view.environment;
        const Vec3 toSun = normalize(environment.sun.direction);
        const auto cascades =
            computeCascades(camera, aspect, toSun, environment.shadowDistance, options.shadowResolution);
        const float tanY = std::tan(camera.fovY * 0.5f);
        constexpr float kFivePercent = 1.7308f; // exp(-x²) = 0.05

        FrameData frame{};
        frame.viewProjection = camera.projection(aspect) * camera.view();
        for (uint32_t i = 0; i < kCascadeCount; ++i) {
            frame.shadowViewProjection[i] = cascades[i].viewProjection;
            frame.cascadeFar[i] = cascades[i].farDepth;
            frame.cascadeTexel[i] = cascades[i].texelSize;
        }
        frame.eye = toVec4(camera.position, camera.nearPlane);
        frame.forward = toVec4(camera.forward(), 0);
        frame.right = toVec4(camera.right() * (tanY * aspect), 0);
        frame.up = toVec4(cross(camera.right(), camera.forward()) * tanY, 0);
        frame.toSun = toVec4(toSun, 0);
        frame.sunColor = toVec4(environment.sun.color, 0);
        frame.ambientSky = toVec4(environment.ambientSky, 0);
        frame.ambientGround = toVec4(environment.ambientGround, 0);
        frame.sky = toVec4(environment.sky, 0);
        frame.horizon =
            toVec4(environment.horizon, environment.fogDistance > 0 ? kFivePercent / environment.fogDistance : 0);
        frame.cellsPerPixelX = static_cast<float>(LampGrid::kWidth) / static_cast<float>(screen.width);
        frame.cellsPerPixelY = static_cast<float>(LampGrid::kHeight) / static_cast<float>(screen.height);
        frame.shadowMap = shadowMap.id;
        frame.shadowTexelUv = 1.0f / static_cast<float>(options.shadowResolution);
        frame.softShadows = options.softShadows;
        frame.lampShadowMap = lampShadowMap.id;
        frame.lampShadowTexelUv = 1.0f / static_cast<float>(options.lampShadowResolution);
        frame.occlusion = occlusion ? occlusion->result().id : 0;
        frame.occlusionDepth = occlusion ? occlusion->depth().id : 0;
        frame.time = view.time;
        frame.focus = camera.focus;
        return frame;
    }

    static GpuLamp describe(const Lamp& lamp, const LampShadows::Chosen* shadow, const LampShadows::Chosen* scenery = nullptr) {
        GpuLamp gpu{lamp.position, std::max(lamp.range, 0.01f), lamp.color, 0, lamp.direction, 1, 0, 0, 0, 0, 0, lamp.painted, lamp.size, 0};
        if (lamp.angle > 0) { // some aos poucos no último quinto do facho
            const float outer = std::cos(std::min(lamp.angle * 0.5f, radians(179)));
            const float inner = std::cos(std::min(lamp.angle * 0.5f, radians(179)) * 0.8f);
            gpu.coneScale = 1 / std::max(inner - outer, 1e-4f);
            gpu.coneOffset = -outer * gpu.coneScale;
        }
        if (shadow) {
            gpu.shadowLayer = shadow->layer + 1;
            gpu.shadowFaces = shadow->faces;
            gpu.shadowStrength = shadow->strength;
            gpu.shadowTexel = shadow->texel;
        }
        if (scenery) gpu.sceneryLayer = scenery->layer + 1;
        return gpu;
    }

    // Quanto vale a sombra de cada lâmpada pintada: a parte dela na luz que chega a quem se move, pelo tamanho com que ele aparece.
    void weighPainted(const View& view, Vec3 eye) {
        paintedWeights.clear();
        if (std::ranges::none_of(view.lamps, [](const Lamp& lamp) { return lamp.painted > 0; })) return;
        paintedWeights.assign(view.lamps.size(), 0);
        for (const Batch& batch : view.batches) {
            if (batch.mesh.id == 0 || batch.mesh.id > meshes.size()) continue; // upload() reclama
            for (const Instance& instance : batch.instances) {
                if (instance.glow > 0) continue;
                const float radius = length(instance.scale * meshes[batch.mesh.id - 1].bounds);
                if (radius > kLargestMover) continue;
                arrivals.clear();
                float total = 0;
                for (uint32_t i = 0; i < view.lamps.size(); ++i) {
                    const Lamp& lamp = view.lamps[i];
                    if (!(lamp.painted > 0) || !(lamp.range > 0)) continue;
                    const float distance = length(lamp.position - instance.position);
                    const float ratio = distance * distance / (lamp.range * lamp.range);
                    if (ratio >= 1) continue;
                    const float arriving = std::max({lamp.color.x, lamp.color.y, lamp.color.z}) * (1 - ratio * ratio) * (1 - ratio * ratio) / (distance * distance + 1);
                    arrivals.push_back({arriving, i});
                    total += arriving;
                }
                if (total <= 0) continue;
                const float shown = radius / (0.5f + length(instance.position - eye));
                for (const auto& [arriving, i] : arrivals) paintedWeights[i] += arriving / total * shown;
            }
        }
    }

    // Sem lâmpadas à vista, a quantidade fica em zero e o shader pula a conta.
    uint32_t uploadLamps(rhi::CommandList& commands, const View& view, float aspect, FrameData& frame) {
        const Vec3 eye = view.camera.watched();
        lampSpheres.clear();
        for (const Lamp& lamp : view.lamps) lampSpheres.push_back(toVec4(lamp.position, std::max(lamp.range, 0.0f)));
        lampOrder.resize(lampSpheres.size());
        lampOrder.resize(cull(lampSpheres, cameraPlanes(frame.viewProjection), lampOrder.data()));
        if (lampOrder.size() > kMaxLamps) {
            const auto distance = [&](uint32_t i) { return length(view.lamps[i].position - eye); };
            std::ranges::nth_element(lampOrder, lampOrder.begin() + kMaxLamps, {}, distance);
            lampOrder.resize(kMaxLamps);
        }
        visibleSpheres.clear();
        for (const uint32_t i : lampOrder) visibleSpheres.push_back(lampSpheres[i]);
        grid.build(view.camera, aspect, visibleSpheres);
        if (grid.entries().empty()) lampOrder.clear(); // passou rente a uma quina da imagem: não ilumina nada

        // Com a luz indireta, as que estão fora da vista também contam: a luz delas bate e volta.
        unseenLamps.clear();
        if (surroundings) {
            shownLamps.assign(view.lamps.size(), false);
            for (const uint32_t i : lampOrder) shownLamps[i] = true;
            const float reach = LightProbes::kSpacing[0] * LightProbes::kWidth * 0.5f;
            for (uint32_t i = 0; i < view.lamps.size(); ++i)
                if (!shownLamps[i] && length(view.lamps[i].position - eye) < view.lamps[i].range + reach) unseenLamps.push_back(i);
        }
        weighPainted(view, eye);
        lampShadows.choose(eye, view.lamps, lampOrder, unseenLamps, paintedWeights, std::clamp(view.time - shadowTime, 0.0f, 0.1f));
        shadowTime = view.time;
        shadowOf.assign(view.lamps.size(), nullptr);
        sceneryOf.assign(view.lamps.size(), nullptr);
        for (const LampShadows::Chosen& chosen : lampShadows.chosen()) {
            const bool scenery = chosen.part == LampShadows::Part::Scenery;
            (scenery ? sceneryOf : shadowOf)[chosen.lamp] = &chosen;
            if (scenery) ++frame.paintedLamps;
        }
        if (!lampShadows.chosen().empty()) frame.lampShadowViewProjection = uploadSpan(commands, lampShadows.matrices());
        if (lampOrder.empty()) return 0;
        gpuLamps.clear();
        for (const uint32_t i : lampOrder) gpuLamps.push_back(describe(view.lamps[i], shadowOf[i], sceneryOf[i]));
        frame.lamps = uploadSpan(commands, std::span<const GpuLamp>(gpuLamps));
        frame.lampCells = uploadSpan(commands, grid.cells());
        frame.lampEntries = uploadSpan(commands, grid.entries());
        if (!frame.lampShadowViewProjection) frame.lampShadowViewProjection = uploadSpan(commands, lampShadows.matrices());
        frame.lampCount = static_cast<uint32_t>(gpuLamps.size());
        return frame.lampCount;
    }

    void upload(rhi::CommandList& commands, std::span<const Batch> batches, std::vector<UploadedBatch>& list) {
        for (const Batch& batch : batches) {
            if (batch.instances.empty()) continue;
            if (batch.mesh.id == 0 || batch.mesh.id > meshes.size()) throw std::invalid_argument("malha inválida");
            const Mesh& mesh = meshes[batch.mesh.id - 1];
            if (mesh.skin && (batch.boneCount == 0 || batch.bones.empty())) throw std::invalid_argument("malha sem os ossos");
            for (const std::span<const uint32_t> colors : {batch.paints, batch.tints})
                if (mesh.skin && !colors.empty() && colors.size() != batch.bones.size()) throw std::invalid_argument("uma cor por osso");
            if (mesh.shapeCount > 0 && batch.weights.size() * batch.boneCount != batch.bones.size() * batch.shapeCount)
                throw std::invalid_argument("um peso por forma em cada pose");
            const size_t first = spheres.size();
            bool smooth = false;
            for (const Instance& instance : batch.instances) {
                const float reach = mesh.skin && !batch.reaches.empty() ? batch.reaches[instance.surface >> 16] : 0;
                const Vec3 s = instance.scale;
                spheres.push_back(toVec4(instance.position, reach > 0 ? reach * std::max({std::abs(s.x), std::abs(s.y), std::abs(s.z)}) : length(s * mesh.bounds)));
                smooth = smooth || isSmooth(instance);
            }
            UploadedBatch added{.mesh = &mesh, .instances = uploadSpan(commands, batch.instances), .spheres = std::span(spheres).subspan(first), .source = &batch, .smooth = smooth};
            if (mesh.skin) {
                added.bones = uploadOnce(commands, batch.bones);
                added.boneCount = batch.boneCount;
                added.paints = uploadOnce(commands, batch.paints);
                added.tints = uploadOnce(commands, batch.tints);
            }
            if (mesh.shapeCount > 0) added.weights = uploadOnce(commands, batch.weights);
            list.push_back(added);
        }
    }

    // As partes de um modelo usam as mesmas poses: sobem uma vez só.
    template <class T>
    rhi::GpuAddress uploadOnce(rhi::CommandList& commands, std::span<const T> data) {
        if (data.empty()) return 0;
        const auto known = std::ranges::find(sent, static_cast<const void*>(data.data()), &Sent::first);
        if (known != sent.end()) return known->second;
        return sent.emplace_back(data.data(), uploadSpan(commands, data)).second;
    }

    // Escolhe os objetos opacos dentro do volume, para um ou mais drawVisible().
    uint32_t select(rhi::CommandList& commands, const CullPlanes& planes) {
        visible.clear();
        uint32_t total = 0;
        for (const UploadedBatch& batch : opaque) {
            const rhi::Transient memory = commands.allocate(batch.spheres.size() * sizeof(uint32_t));
            indices.resize(batch.spheres.size());
            const uint32_t count = cull(batch.spheres, planes, indices.data());
            uint32_t smooth = 0;
            if (batch.smooth) {
                const auto last = indices.begin() + count;
                smooth = static_cast<uint32_t>(last - std::partition(indices.begin(), last, [&](uint32_t i) { return !isSmooth(batch.source->instances[i]); }));
            }
            std::memcpy(memory.data, indices.data(), count * sizeof(uint32_t));
            visible.push_back({memory.address, count, smooth});
            total += count;
        }
        return total;
    }

    // Só redesenha as camadas em que algo mudou: em uma cena parada, nenhuma.
    uint32_t drawLampShadows(rhi::CommandList& commands, rhi::GpuAddress frame, std::span<const Lamp> lamps) {
        uint32_t total = 0;
        bool drawing = false;
        for (const LampShadows::Chosen& chosen : lampShadows.chosen()) {
            gatherCasters(lamps[chosen.lamp], chosen.part);
            terrain.gather(lamps[chosen.lamp].position, chosen.part == LampShadows::Part::Movers ? -1.0f : lamps[chosen.lamp].range);
            indices.resize(casters.size());
            for (uint32_t face = 0; face < chosen.faces; ++face) {
                const uint32_t layer = chosen.layer + face;
                const CullPlanes planes = cameraPlanes(lampShadows.matrices()[layer]);
                const uint32_t count = cull(casterSpheres, planes, indices.data());
                uint64_t contents = count;
                for (uint32_t i = 0; i < count; ++i)
                    contents = mix(contents, std::as_bytes(std::span(&casters[indices[i]].summary, 1)));
                terrain.aim(planes, contents);
                if (!lampShadows.changed(layer, contents)) continue;
                if (!drawing) commands.transition(lampShadowMap, rhi::TextureState::DepthTarget);
                drawing = true;
                commands.beginPass({.background = {}, .color = {}, .resolve = {}, .depth = lampShadowMap, .depthLayer = layer});
                if (count > 0) drawCasters(commands, frame, count, kSunMaps + 1 + layer);
                terrain.drawAimed(commands, frame, kSunMaps + 1 + layer);
                commands.endPass();
                total += count;
            }
        }
        if (drawing) commands.transition(lampShadowMap, rhi::TextureState::ShaderRead);
        return total;
    }

    // ---- luz indireta e reflexos
    struct Capturing { // neste quadro
        bool probes = false;
        bool panorama = false;
    };

    // Põe em frame o que os shaders vão ler e decide o que medir de novo.
    Capturing prepareSurroundings(const View& view, FrameData& frame) {
        Capturing capturing;
        if (!surroundings) return capturing;
        const auto now = std::chrono::steady_clock::now();
        const bool due = now - lastCapture >= kCapturePause;
        const Vec3 eye = view.camera.watched();
        if (surroundings->hasLight() && view.environment.indirect > 0) {
            watchLight(view, now);
            probes.move(eye);
            frame.probeLevels = probes.levels();
            frame.probeLight = surroundings->light().id;
            frame.probeSight = surroundings->sight().id;
            frame.indirect = view.environment.indirect;
            capturing.probes = due;
        }
        if (surroundings->hasPanorama() && !view.camera.isFlat() && reflects(view, cameraPlanes(frame.viewProjection))) {
            capturing.panorama = due || !panoramaReady || length(eye - panoramaCenter) > 1;
            if (capturing.panorama) panoramaCenter = eye;
            panoramaReady = true;
            frame.panoramaCenter = panoramaCenter;
            frame.panoramaCount = static_cast<uint32_t>(surroundings->panorama().size());
            frame.panoramaSize = surroundings->panoramaSize();
            for (uint32_t i = 0; i < frame.panoramaCount; ++i) frame.panorama[i] = surroundings->panorama()[i].id;
            frame.traceCount = static_cast<uint32_t>(surroundings->trace().size());
            for (uint32_t i = 0; i < frame.traceCount; ++i) frame.trace[i] = surroundings->trace()[i].id;
        } else panoramaReady = false;
        if (capturing.probes || capturing.panorama) {
            lastCapture = now;
            const Cascade wide = wideCascade(eye, kWideRadius, normalize(view.environment.sun.direction), SurroundingsPass::kWideShadow);
            frame.shadowViewProjection[kCascadeCount] = wide.viewProjection;
            frame.wideTexel = wide.texelSize;
            frame.wideShadowMap = surroundings->wideShadow().id;
        }
        return capturing;
    }

    // Outra cena recomeça do zero; uma luz por perto que acende ou apaga apressa as medidas.
    void watchLight(const View& view, std::chrono::steady_clock::time_point now) {
        const auto strength = [](Vec3 color) { return std::max({color.x, color.y, color.z, 0.0f}); };
        const Environment& environment = view.environment;
        float total = (strength(environment.sun.color) + strength(environment.ambientSky) + strength(environment.ambientGround)) * 20;
        const Vec3 eye = view.camera.watched();
        for (const Lamp& lamp : view.lamps) // com a distância pesando devagar: andar não conta como mudança
            if (!(lamp.painted > 0))
            total += strength(lamp.color) * std::max(lamp.range, 0.0f) * std::clamp(2 - length(lamp.position - eye) / 32, 0.0f, 1.0f);
        // Compara com a média do último meio segundo, para o tremular do fogo não contar.
        const float passed = std::chrono::duration<float>(now - std::exchange(lastWatch, now)).count();
        if (std::exchange(measuredScene, view.scene) != view.scene) probes.forget();
        else if (std::abs(total - usualLight) > 0.12f * std::max(usualLight, total)) probes.refresh();
        else {
            usualLight += (total - usualLight) * (1 - std::exp(-passed / 0.5f));
            return;
        }
        usualLight = total;
    }

    // Se algo à vista é liso o bastante para refletir o que há em volta.
    bool reflects(const View& view, const CullPlanes& planes) {
        for (const TerrainBatch& batch : view.terrains)
            if (batch.roughness < SurroundingsPass::kSmooth) return true;
        for (const std::vector<UploadedBatch>* list : {&opaque, &glass})
            for (const UploadedBatch& batch : *list) {
                if (!batch.smooth) continue;
                indices.resize(batch.spheres.size());
                const uint32_t count = cull(batch.spheres, planes, indices.data());
                for (uint32_t i = 0; i < count; ++i)
                    if (isSmooth(batch.source->instances[indices[i]])) return true;
            }
        return false;
    }

    void drawSurroundings(rhi::CommandList& commands, rhi::GpuAddress frame, const View& view, const FrameData& data, Capturing capturing) {
        if (data.indirect > 0) surroundings->clear(commands, frame, probes.cleared());
        if (!capturing.probes && !capturing.panorama) return;

        const Vec3 sunColor = view.environment.sun.color;
        const rhi::TextureHandle wide = surroundings->wideShadow();
        commands.transition(wide, rhi::TextureState::DepthTarget);
        commands.beginPass({.background = {}, .color = {}, .resolve = {}, .depth = wide});
        if (std::max({sunColor.x, sunColor.y, sunColor.z}) > 0) {
            const CullPlanes planes = shadowPlanes(data.shadowViewProjection[kCascadeCount]);
            select(commands, planes);
            commands.setPipeline(shadowPipeline);
            drawVisible(commands, frame, kCascadeCount);
            terrain.drawDepth(commands, frame, planes, TerrainPass::Depth::Sun, kCascadeCount);
        }
        commands.endPass();
        commands.transition(wide, rhi::TextureState::ShaderRead);

        if (capturing.probes) captureProbes(commands, frame, view);
        if (capturing.panorama) {
            beginCapture();
            collectCaptured(panoramaCenter, 0, 0.01f, true);
            terrain.collect(panoramaCenter, 0, 3);
            addFaces(commands, view, panoramaCenter, SurroundingsPass::panoramaFace, true);
            surroundings->beginPanorama(commands);
            drawCaptured(commands, frame);
            surroundings->endPanorama(commands, frame);
        }
    }

    void captureProbes(rhi::CommandList& commands, rhi::GpuAddress frame, const View& view) {
        const Vec3 eye = view.camera.watched();
        const std::span<const LightProbes::Turn> turns = probes.next(eye, probes.settled() ? kSteadyProbes : SurroundingsPass::kMaxProbes);
        const uint32_t budget = probes.settled() ? kSteadyTriangles : kCaptureTriangles;
        beginCapture();
        uint32_t count = 0;
        uint32_t triangles = 0;
        size_t tests = 0;
        for (; count < turns.size() && triangles < budget && tests < kCaptureTests; ++count) {
            const Vec3 center = turns[count].position;
            triangles += collectCaptured(center, count * 6, kSmallest, false); // quem se mexe com ossos não fica no lugar
            triangles += terrain.collect(center, count * 6, 1);
            tests += spheres.size();
            addFaces(commands, view, center, [&](uint32_t face) { return SurroundingsPass::probeFace(count, face); }, false);
            probes.measured(turns[count]);
        }
        surroundings->beginProbes(commands);
        drawCaptured(commands, frame);
        surroundings->endProbes(commands, frame, turns.first(count));
    }

    void beginCapture() {
        captured.clear();
        captureFaces.clear();
        terrain.clearCollected();
    }

    // Objetos opacos vistos de um ponto, nas seis vistas a partir de firstView. smallest: raio sobre distância a partir do
    // qual um objeto conta. Devolve quantos triângulos são.
    uint32_t collectCaptured(Vec3 center, uint32_t firstView, float smallest, bool skinned) {
        uint32_t triangles = 0;
        for (uint32_t batch = 0; batch < opaque.size(); ++batch) {
            const UploadedBatch& list = opaque[batch];
            if (list.boneCount > 0 && !skinned) continue;
            const size_t count = std::min(list.spheres.size(), size_t{1} << SurroundingsPass::kViewShift);
            uint32_t views = 0;
            for (uint32_t i = 0; i < count; ++i) {
                const Vec4& sphere = list.spheres[i];
                const Vec3 offset = Vec3{sphere.x, sphere.y, sphere.z} - center;
                if (sphere.w * sphere.w < dot(offset, offset) * smallest * smallest) continue;
                const uint32_t faces = facesTouched(offset, sphere.w);
                for (uint32_t face = 0; face < 6; ++face) {
                    if ((faces >> face & 1) == 0) continue;
                    captured.push_back({batch, i | (firstView + face) << SurroundingsPass::kViewShift});
                    ++views;
                }
            }
            triangles += views * (list.mesh->indexCount / 3);
        }
        return triangles;
    }

    template <class FaceAt>
    void addFaces(rhi::CommandList& commands, const View& view, Vec3 center, FaceAt&& faceAt, bool sharp) {
        nearLamps.clear();
        for (uint32_t i = 0; i < view.lamps.size(); ++i) {
            const Lamp& lamp = view.lamps[i];
            const float distance = length(lamp.position - center);
            constexpr float kFurther = 24; // o que se vê do ponto pode estar iluminado por uma lâmpada que não o alcança
            if (!(lamp.painted > 0) && distance < lamp.range + kFurther)
                nearLamps.push_back({lamp.range * std::max({lamp.color.x, lamp.color.y, lamp.color.z}) / (1 + distance), i});
        }
        const size_t kept = std::min(nearLamps.size(), sharp ? kCaptureLamps * 2 : kCaptureLamps);
        std::ranges::partial_sort(nearLamps, nearLamps.begin() + static_cast<std::ptrdiff_t>(kept), std::ranges::greater{});
        captureLamps.clear();
        for (size_t i = 0; i < kept; ++i) captureLamps.push_back(describe(view.lamps[nearLamps[i].second], shadowOf[nearLamps[i].second]));
        const rhi::GpuAddress lamps = uploadSpan(commands, std::span<const GpuLamp>(captureLamps));
        for (uint32_t face = 0; face < 6; ++face) {
            CaptureFace added = faceAt(face);
            added.center = center;
            added.lamps = lamps;
            added.lampCount = static_cast<uint32_t>(kept);
            added.sharp = sharp;
            captureFaces.push_back(added);
        }
    }

    void drawCaptured(rhi::CommandList& commands, rhi::GpuAddress frame) {
        const rhi::GpuAddress faces = uploadSpan(commands, std::span<const CaptureFace>(captureFaces));
        terrain.drawCollected(commands, frame, faces);
        if (captured.empty()) return;
        // Junta por lote: um desenho só para todas as vistas.
        batchStart.assign(opaque.size() + 1, 0);
        for (const Captured& found : captured) ++batchStart[found.batch + 1];
        for (size_t i = 1; i < batchStart.size(); ++i) batchStart[i] += batchStart[i - 1];
        indices.resize(captured.size());
        batchNext.assign(batchStart.begin(), batchStart.end());
        for (const Captured& found : captured) indices[batchNext[found.batch]++] = found.packed;
        const rhi::GpuAddress order = uploadSpan(commands, std::span<const uint32_t>(indices));
        commands.setPipeline(capturePipeline);
        for (size_t i = 0; i < opaque.size(); ++i) {
            const uint32_t count = batchStart[i + 1] - batchStart[i];
            if (count == 0) continue;
            PushConstants packed = constants(frame, opaque[i], order + batchStart[i] * sizeof(uint32_t), 0);
            packed.captures = faces;
            draw(commands, opaque[i], packed, count);
        }
    }

    // ---- sombra das lâmpadas
    void gatherCasters(const Lamp& lamp, LampShadows::Part part) {
        casters.clear();
        casterSpheres.clear();
        for (uint32_t batch = 0; batch < opaque.size(); ++batch) {
            const UploadedBatch& list = opaque[batch];
            for (uint32_t i = 0; i < list.spheres.size(); ++i) {
                const Vec4& sphere = list.spheres[i];
                const Vec3 offset = Vec3{sphere.x, sphere.y, sphere.z} - lamp.position;
                const float reach = lamp.range + sphere.w;
                if (dot(offset, offset) > reach * reach) continue;
                if (part != LampShadows::Part::All && (list.source->instances[i].glow > 0) != (part == LampShadows::Part::Scenery)) continue;
                casters.push_back({batch, i, summarize(list, list.source->instances[i])});
                casterSpheres.push_back(sphere);
            }
        }
    }

    static uint64_t summarize(const UploadedBatch& batch, const Instance& instance) {
        const Vec3 p = instance.position;
        const Quat q = instance.rotation;
        const Vec3 s = instance.scale;
        const std::array place{p.x, p.y, p.z, q.x, q.y, q.z, q.w, s.x, s.y, s.z};
        const uint64_t hash = mix(batch.source->mesh.id, std::as_bytes(std::span(place)));
        if (batch.boneCount == 0) return hash;
        const size_t pose = instance.surface >> 16;
        const uint64_t posed = mix(hash, std::as_bytes(batch.source->bones.subspan(pose * batch.boneCount, batch.boneCount)));
        if (batch.weights == 0) return posed;
        return mix(posed, std::as_bytes(batch.source->weights.subspan(pose * batch.source->shapeCount, batch.source->shapeCount)));
    }

    // Os primeiros count de indices, que apontam para casters e estão em ordem de lote.
    void drawCasters(rhi::CommandList& commands, rhi::GpuAddress frame, uint32_t count, uint32_t matrix) {
        const rhi::Transient order = commands.allocate(count * sizeof(uint32_t));
        for (uint32_t i = 0; i < count; ++i) static_cast<uint32_t*>(order.data)[i] = casters[indices[i]].index;
        commands.setPipeline(lampShadowPipeline);
        for (uint32_t first = 0; first < count;) {
            const uint32_t batch = casters[indices[first]].batch;
            uint32_t end = first + 1;
            while (end < count && casters[indices[end]].batch == batch) ++end;
            draw(commands, opaque[batch], constants(frame, opaque[batch], order.address + first * sizeof(uint32_t), matrix), end - first);
            first = end;
        }
    }

    static PushConstants constants(rhi::GpuAddress frame, const UploadedBatch& batch, rhi::GpuAddress visible, uint32_t matrix) {
        return {.frame = frame,
                .vertices = batch.mesh->vertices,
                .instances = batch.instances,
                .visible = visible,
                .matrix = matrix,
                .boneCount = batch.boneCount,
                .skin = batch.mesh->skin,
                .bones = batch.bones,
                .paints = batch.paints,
                .colored = (batch.paints ? 1u : 0u) | (batch.tints ? 2u : 0u),
                .shapeCounts = batch.weights ? batch.mesh->shapeCount | batch.source->shapeCount << 16 : 0,
                .shapes = batch.mesh->shapes,
                .weights = batch.weights,
                .tints = batch.tints};
    }

    static void push(rhi::CommandList& commands, const PushConstants& constants) {
        commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
    }

    static void draw(rhi::CommandList& commands, const UploadedBatch& batch, const PushConstants& constants, uint32_t instances) {
        push(commands, constants);
        commands.setIndexBuffer(batch.mesh->indices);
        if (batch.source->mirrored) commands.setMirrored(true);
        commands.drawIndexed(batch.mesh->indexCount, instances);
        if (batch.source->mirrored) commands.setMirrored(false);
    }

    void drawVisible(rhi::CommandList& commands, rhi::GpuAddress frame, uint32_t matrix, Part part = Part::All) {
        for (size_t i = 0; i < opaque.size(); ++i) {
            const uint32_t dull = visible[i].count - visible[i].smooth;
            const uint32_t first = part == Part::Smooth ? dull : 0;
            const uint32_t count = part == Part::All ? visible[i].count : part == Part::Dull ? dull : visible[i].smooth;
            if (count == 0) continue;
            draw(commands, opaque[i], constants(frame, opaque[i], visible[i].indices + first * sizeof(uint32_t), matrix), count);
        }
    }

    // De trás para a frente, juntando vizinhos da mesma malha em um desenho só.
    void drawTransparent(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, const View& view,
                         RenderStats& stats) {
        const Camera& camera = view.camera;
        sorted.clear();
        for (uint32_t i = 0; i < view.particles.size(); ++i) {
            const auto& [center, radius] = view.particles[i].bounds;
            const Vec4 sphere = toVec4(center, radius);
            uint32_t found = 0;
            if (cull(std::span(&sphere, 1), planes, &found) == 0) continue;
            sorted.push_back({dot(center - camera.position, camera.forward()), kParticles, i});
            stats.particles += static_cast<uint32_t>(view.particles[i].particles.size());
        }
        for (const SpritePass::Item& item : shownSprites) sorted.push_back({item.depth, kSprites, item.sprite});
        for (uint32_t batch = 0; batch < glass.size(); ++batch) {
            const std::span<const Vec4> list = glass[batch].spheres;
            indices.resize(list.size());
            const uint32_t count = cull(list, planes, indices.data());
            for (uint32_t i = 0; i < count; ++i) {
                const Vec4& sphere = list[indices[i]];
                const Vec3 offset = Vec3{sphere.x, sphere.y, sphere.z} - camera.position;
                sorted.push_back({dot(offset, camera.forward()), batch, indices[i]});
            }
        }
        if (sorted.empty()) return;
        std::ranges::stable_sort(sorted, std::ranges::greater{}, &SortedInstance::depth);

        const rhi::Transient order = commands.allocate(sorted.size() * sizeof(uint32_t));
        for (size_t i = 0; i < sorted.size(); ++i) static_cast<uint32_t*>(order.data)[i] = sorted[i].index;
        rhi::PipelineHandle current;
        const auto use = [&](rhi::PipelineHandle pipeline) {
            if (current.id != pipeline.id) commands.setPipeline(pipeline);
            current = pipeline;
        };
        for (size_t first = 0; first < sorted.size();) {
            if (sorted[first].batch == kParticles) {
                use(particlePipeline);
                drawParticles(commands, frame, view.particles[sorted[first].index]);
                ++first;
                continue;
            }
            size_t end = first + 1;
            while (end < sorted.size() && sorted[end].batch == sorted[first].batch) ++end;
            if (sorted[first].batch == kSprites) {
                use(sprites.pipeline());
                sprites.draw(commands, frame, order.address + first * sizeof(uint32_t), static_cast<uint32_t>(end - first));
                first = end;
                continue;
            }
            use(glassPipeline);
            const UploadedBatch& batch = glass[sorted[first].batch];
            draw(commands, batch, constants(frame, batch, order.address + first * sizeof(uint32_t), 0), static_cast<uint32_t>(end - first));
            stats.visible += static_cast<uint32_t>(end - first);
            first = end;
        }
    }

    static void drawParticles(rhi::CommandList& commands, rhi::GpuAddress frame, const ParticleBatch& batch) {
        const ParticleConstants constants{frame,
                                          uploadSpan(commands, batch.particles),
                                          batch.motion.acceleration,
                                          batch.motion.drag,
                                          batch.size,
                                          batch.endSize,
                                          batch.color.packed(),
                                          batch.endColor.packed(),
                                          batch.glow,
                                          batch.stretch,
                                          batch.texture};
        commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
        commands.draw(static_cast<uint32_t>(batch.particles.size()) * 6);
    }

    rhi::Device& device;
    std::filesystem::path shaderDir;
    GraphicsOptions options;
    uint32_t samples = 1;

    rhi::PipelineHandle opaquePipeline;
    rhi::PipelineHandle dullPipeline; // o mesmo, para o que não reflete o que há em volta
    rhi::PipelineHandle glassPipeline;
    rhi::PipelineHandle particlePipeline;
    rhi::PipelineHandle skyPipeline;
    rhi::PipelineHandle depthPipeline;
    rhi::PipelineHandle shadowPipeline;
    rhi::PipelineHandle lampShadowPipeline;
    rhi::PipelineHandle capturePipeline;
    rhi::PipelineHandle firstPipeline; // só a profundidade, antes da cor
    rhi::TextureHandle shadowMap;
    rhi::TextureHandle lampShadowMap; // vazia se as lâmpadas não fazem sombra

    Extent2D targetSize{};
    rhi::TextureHandle light;        // resultado linear da cena
    rhi::TextureHandle lightSamples; // com várias amostras por pixel; vazia sem suavização
    rhi::TextureHandle depth;
    TerrainPass terrain;
    SpritePass sprites;
    std::optional<OcclusionPass> occlusion;
    std::optional<SurroundingsPass> surroundings;
    LightProbes probes;
    std::chrono::steady_clock::time_point lastCapture{};
    std::chrono::steady_clock::time_point lastWatch{};
    float usualLight = 0;       // soma das luzes por perto
    uint32_t measuredScene = 0; // View::scene
    Vec3 panoramaCenter;
    bool panoramaReady = false;
    FinishPass finish;

    std::vector<Mesh> meshes;
    std::vector<uint32_t> freeMeshes; // números sem uso

    // Refeitos a cada quadro; guardados só para reaproveitar a memória.
    std::vector<Vec4> spheres;
    using Sent = std::pair<const void*, rhi::GpuAddress>; // poses e cores deste quadro
    std::vector<Sent> sent;
    std::vector<UploadedBatch> opaque;
    std::vector<UploadedBatch> glass;
    std::vector<Visible> visible; // um por item de opaque
    std::vector<SortedInstance> sorted;
    std::span<const SpritePass::Item> shownSprites;
    std::vector<uint32_t> indices;
    std::vector<Caster> casters;
    std::vector<Vec4> casterSpheres; // um por caster
    LampGrid grid;
    LampShadows lampShadows;
    std::vector<const LampShadows::Chosen*> shadowOf; // por lâmpada da cena
    std::vector<const LampShadows::Chosen*> sceneryOf; // idem, o cenário visto pelas pintadas
    std::vector<float> paintedWeights; // idem; vazia se não há pintadas
    float shadowTime = 0; // View::time do último quadro
    std::vector<std::pair<float, uint32_t>> arrivals;
    std::vector<Vec4> lampSpheres;
    std::vector<Vec4> visibleSpheres;
    std::vector<uint32_t> lampOrder;
    std::vector<GpuLamp> gpuLamps;
    std::vector<uint32_t> unseenLamps; // fora da vista, mas perto
    std::vector<bool> shownLamps;      // por lâmpada da cena
    std::vector<std::pair<float, uint32_t>> nearLamps;
    std::vector<GpuLamp> captureLamps;
    std::vector<CaptureFace> captureFaces;
    std::vector<Captured> captured;
    std::vector<uint32_t> batchStart; // em indices, por item de opaque
    std::vector<uint32_t> batchNext;
};

Renderer::Renderer(rhi::Device& device, const std::filesystem::path& shaderDir, const GraphicsOptions& options)
    : impl_(std::make_unique<Impl>(device, shaderDir, options)) {}
Renderer::~Renderer() = default;

void Renderer::setOptions(const GraphicsOptions& options) {
    GraphicsOptions same = impl_->options;
    same.brightness = options.brightness;
    if (same == options) impl_->options = options; // só muda a conta final: não há o que refazer
    else impl_->apply(options);
}
const GraphicsOptions& Renderer::options() const { return impl_->options; }

MeshHandle Renderer::createMesh(const MeshData& data) {
    Vec3 reach;
    for (const Vertex& vertex : data.vertices) {
        reach.x = std::max(reach.x, std::abs(vertex.position.x));
        reach.y = std::max(reach.y, std::abs(vertex.position.y));
        reach.z = std::max(reach.z, std::abs(vertex.position.z));
    }
    return createMesh(data, {}, reach);
}

MeshHandle Renderer::createMesh(const MeshData& data, std::span<const SkinVertex> skin, Vec3 reach, std::span<const uint32_t> slots,
                                std::span<const ShapeVertex> shapes) {
    if (!skin.empty() && skin.size() != data.vertices.size()) throw std::invalid_argument("ossos não batem com os vértices");
    if (shapes.size() != slots.size() * data.vertices.size() || (!slots.empty() && skin.empty())) throw std::invalid_argument("formas não batem com os vértices");
    rhi::Device& device = impl_->device;
    Impl::Mesh mesh;
    mesh.vertexBuffer = device.createBuffer(std::as_bytes(std::span(data.vertices)));
    mesh.vertices = device.address(mesh.vertexBuffer);
    mesh.indices = device.createBuffer(std::as_bytes(std::span(data.indices)));
    mesh.indexCount = static_cast<uint32_t>(data.indices.size());
    mesh.bounds = reach;
    if (!skin.empty()) {
        mesh.skinBuffer = device.createBuffer(std::as_bytes(skin));
        mesh.skin = device.address(mesh.skinBuffer);
    }
    if (!slots.empty()) {
        std::vector<ShapeVertex> all;
        all.reserve(slots.size() + shapes.size());
        for (const uint32_t slot : slots) all.push_back({{}, slot});
        all.insert(all.end(), shapes.begin(), shapes.end());
        mesh.shapeBuffer = device.createBuffer(std::as_bytes(std::span(all)));
        mesh.shapes = device.address(mesh.shapeBuffer);
        mesh.shapeCount = static_cast<uint32_t>(slots.size());
    }
    if (impl_->freeMeshes.empty()) {
        impl_->meshes.push_back(mesh);
        return {static_cast<uint32_t>(impl_->meshes.size())};
    }
    const uint32_t id = impl_->freeMeshes.back();
    impl_->freeMeshes.pop_back();
    impl_->meshes[id - 1] = mesh;
    return {id};
}

void Renderer::destroyMesh(MeshHandle handle) {
    if (handle.id == 0) return;
    Impl::Mesh& mesh = impl_->meshes.at(handle.id - 1);
    for (const rhi::BufferHandle buffer : {mesh.vertexBuffer, mesh.skinBuffer, mesh.shapeBuffer, mesh.indices}) impl_->device.destroy(buffer);
    mesh = {};
    impl_->freeMeshes.push_back(handle.id);
}

RenderStats Renderer::render(rhi::CommandList& commands, const View& view) { return impl_->render(commands, view); }

} // namespace eng
