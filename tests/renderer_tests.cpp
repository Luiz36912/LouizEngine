#include "check.h"

#include "cascades.h"
#include "culling.h"
#include "lamp_grid.h"
#include "lamp_shadows.h"
#include "light_probes.h"
#include "surroundings_pass.h"

#include <engine/animation/pose_data.h>
#include <engine/core/bytes.h>
#include <engine/renderer/renderer.h>
#include <engine/scene_renderer/scene_renderer.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace eng;

namespace {

constexpr float kAspect = 16.0f / 9.0f;

void cameraCulling() {
    const Camera camera{.position = {0, 0, 10}};
    const CullPlanes planes = cameraPlanes(camera.projection(kAspect) * camera.view());
    const std::vector<Vec4> spheres{
        {0, 0, 0, 1},       // à frente
        {0, 0, 20, 1},      // atrás
        {100, 0, 0, 1},     // fora pela direita
        {0, 0, -50000, 1},  // longe, mas sem limite de distância
        {0, 0, 10.5f, 1},   // atrás, mas encostando no plano próximo
        {0, -100, 0, 1},    // fora por baixo
    };
    std::vector<uint32_t> visible(spheres.size());
    visible.resize(cull(spheres, planes, visible.data()));
    CHECK((visible == std::vector<uint32_t>{0, 3, 4}));
}

// O raio de um ponto da imagem volta para o mesmo ponto ao ser projetado.
void rayMatchesProjection() {
    const Camera camera{.position = {3, 5, 8}, .yaw = 0.6f, .pitch = -0.4f};
    CHECK(length(camera.ray(0, 0, kAspect) - camera.forward()) < 1e-5f);
    const Vec3 point = camera.position + camera.ray(0.5f, -0.75f, kAspect) * 12;
    const Vec4 clip = camera.projection(kAspect) * camera.view() * Vec4{point.x, point.y, point.z, 1};
    CHECK(std::abs(clip.x / clip.w - 0.5f) < 1e-4f && std::abs(std::abs(clip.y / clip.w) - 0.75f) < 1e-4f);
    CHECK(camera.ray(0, 1, kAspect).y > camera.ray(0, -1, kAspect).y);
}

void shadowCulling() {
    const Vec3 toSun{0, 1, 0};
    const auto cascades = computeCascades({}, kAspect, toSun, 100, 2048);
    const CullPlanes planes = shadowPlanes(cascades[0].viewProjection);
    const std::vector<Vec4> spheres{
        {0, 500, -1, 1},  // entre o sol e a cena: projeta sombra
        {0, -500, -1, 1}, // abaixo da cena: não
    };
    std::vector<uint32_t> visible(spheres.size());
    visible.resize(cull(spheres, planes, visible.data()));
    CHECK((visible == std::vector<uint32_t>{0}));
}

void cascadesCoverView() {
    const Camera camera{.position = {30, 5, -12}, .yaw = 0.7f, .pitch = -0.3f};
    const auto cascades = computeCascades(camera, kAspect, normalize(Vec3{0.4f, 0.8f, 0.3f}), 200, 2048);
    const Vec3 forward = camera.forward();
    const Vec3 right = camera.right();
    const Vec3 up = cross(right, forward);
    const float tanY = std::tan(camera.fovY * 0.5f);

    float sliceNear = camera.nearPlane;
    for (const Cascade& cascade : cascades) {
        CHECK(cascade.farDepth > sliceNear);
        for (const float depth : {sliceNear, cascade.farDepth})
            for (const float x : {-1.0f, 1.0f})
                for (const float y : {-1.0f, 1.0f}) {
                    const Vec3 corner =
                        camera.position + (forward + right * (x * tanY * kAspect) + up * (y * tanY)) * depth;
                    const Vec4 p = cascade.viewProjection * toVec4(corner, 1);
                    CHECK(std::abs(p.x) <= 1 && std::abs(p.y) <= 1 && p.z >= 0 && p.z <= 1);
                }
        sliceNear = cascade.farDepth;
    }
    CHECK(std::abs(sliceNear - 200) < 0.01f);
}

// Ao mover a câmera, um ponto fixo deve andar um número inteiro de texels no mapa.
void cascadesAreStable() {
    constexpr uint32_t kResolution = 2048;
    const Vec3 toSun = normalize(Vec3{0.4f, 0.8f, 0.3f});
    const Camera before{.position = {3, 5, 8}};
    const Camera after{.position = {3.37f, 5.11f, 7.77f}, .yaw = 0.2f};
    const auto a = computeCascades(before, kAspect, toSun, 200, kResolution);
    const auto b = computeCascades(after, kAspect, toSun, 200, kResolution);
    for (uint32_t i = 0; i < kCascadeCount; ++i) {
        CHECK(a[i].texelSize == b[i].texelSize);
        const Vec4 p = a[i].viewProjection * Vec4{1, 0, 2, 1};
        const Vec4 q = b[i].viewProjection * Vec4{1, 0, 2, 1};
        const float moved = (p.x - q.x) * 0.5f * kResolution;
        CHECK(std::abs(moved - std::round(moved)) < 0.05f);
    }
}

// Todo ponto visível dentro do alcance de uma lâmpada deve achá-la no seu bloco, com a mesma
// conta do shader. E o bloco não pode listar o mundo inteiro.
void lampsReachTheirPixels() {
    const Camera camera{.position = {3, 5, 8}, .yaw = 0.6f, .pitch = -0.2f};
    const Vec3 forward = camera.forward();
    const Vec3 right = camera.right();
    const Vec3 up = cross(right, forward);
    const float tanY = std::tan(camera.fovY * 0.5f);
    std::mt19937 random(5);
    const auto between = [&](float low, float high) {
        return low + (high - low) * static_cast<float>(random() >> 8) / 16777216.0f;
    };
    std::vector<Vec4> lamps;
    for (int i = 0; i < 400; ++i)
        lamps.push_back({between(-150, 150), between(-20, 20), between(-150, 150), between(0.2f, 25)});
    lamps.push_back({3, 5, 8, 4});     // em volta da câmera
    lamps.push_back({0, 0, -600, 90}); // além da última camada
    LampGrid grid;
    grid.build(camera, kAspect, lamps);

    int seen = 0;
    int missing = 0;
    for (uint32_t lamp = 0; lamp < lamps.size(); ++lamp)
        for (int i = 0; i < 300; ++i) {
            const Vec3 direction{between(-1, 1), between(-1, 1), between(-1, 1)};
            if (length(direction) > 1) continue;
            const Vec3 center{lamps[lamp].x, lamps[lamp].y, lamps[lamp].z};
            const Vec3 offset = center + direction * (lamps[lamp].w * 0.999f) - camera.position;
            const float depth = dot(offset, forward);
            const float x = dot(offset, right) / (depth * tanY * kAspect);
            const float y = -dot(offset, up) / (depth * tanY);
            if (depth <= camera.nearPlane || std::abs(x) >= 1 || std::abs(y) >= 1) continue;
            ++seen;
            const auto column = static_cast<uint32_t>((x * 0.5f + 0.5f) * LampGrid::kWidth);
            const auto row = static_cast<uint32_t>((y * 0.5f + 0.5f) * LampGrid::kHeight);
            const float slice = std::clamp(std::log2(depth) * LampGrid::kSliceScale + LampGrid::kSliceBias, 0.0f,
                                           static_cast<float>(LampGrid::kDepth - 1));
            const uint32_t cell =
                grid.cells()[(static_cast<uint32_t>(slice) * LampGrid::kHeight + row) * LampGrid::kWidth + column];
            const auto list = grid.entries().subspan(cell >> LampGrid::kCountBits,
                                                     cell & ((1u << LampGrid::kCountBits) - 1));
            if (std::ranges::find(list, lamp) == list.end()) ++missing;
        }
    CHECK(seen > 1000 && missing == 0);
    CHECK(grid.entries().size() < LampGrid::kCells * 40);

    // Lâmpadas demais: corta sem passar do limite.
    grid.build(camera, kAspect, std::vector<Vec4>(3000, Vec4{3, 5, 0, 60}));
    CHECK(grid.entries().size() == LampGrid::kMaxEntries);
    for (const uint32_t cell : grid.cells())
        CHECK((cell >> LampGrid::kCountBits) + (cell & ((1u << LampGrid::kCountBits) - 1)) <= grid.entries().size());
}

// Mesma escolha de face do shader.
uint32_t faceTowards(Vec3 ray) {
    const float x = std::abs(ray.x), y = std::abs(ray.y), z = std::abs(ray.z);
    if (x >= y && x >= z) return ray.x > 0 ? 0 : 1;
    if (y >= z) return ray.y > 0 ? 2 : 3;
    return ray.z > 0 ? 4 : 5;
}

// Tudo o que a lâmpada ilumina deve cair dentro do mapa, com a folga do filtro.
void lampFacesCoverTheLight() {
    constexpr uint32_t kResolution = 512;
    const std::vector<Lamp> lamps{{.position = {3, 5, 8}},
                                  {.position = {1, 2, 3}, .direction = normalize(Vec3{1, -2, 0.5f}), .angle = radians(70)},
                                  {.position = {1, 2, 3}, .direction = {0, -1, 0}, .angle = radians(119)}};
    LampShadows shadows;
    shadows.reset(12, kResolution);
    shadows.choose({}, lamps, std::vector<uint32_t>{0, 1, 2});
    CHECK(shadows.chosen().size() == 3);
    std::mt19937 random(3);
    const auto between = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() >> 8) / 16777216.0f; };
    for (const LampShadows::Chosen& chosen : shadows.chosen()) {
        const Lamp& lamp = lamps[chosen.lamp];
        CHECK(chosen.strength == 1 && chosen.faces == (lamp.angle > 0 ? 1u : 6u));
        int tried = 0;
        for (int i = 0; i < 4000; ++i) {
            const Vec3 ray{between(-1, 1), between(-1, 1), between(-1, 1)};
            if (length(ray) < 0.1f) continue;
            if (chosen.faces == 1 && dot(normalize(ray), lamp.direction) < std::cos(lamp.angle * 0.5f)) continue;
            ++tried;
            const uint32_t layer = chosen.layer + (chosen.faces == 1 ? 0 : faceTowards(ray));
            const Vec4 p = shadows.matrices()[layer] * toVec4(lamp.position + ray * 5, 1);
            const float edge = 1 - 2.0f * (LampShadows::kMargin - 0.5f) / kResolution;
            CHECK(p.w > 0 && std::abs(p.x) <= p.w * edge && std::abs(p.y) <= p.w * edge && p.z > 0 && p.z <= p.w);
        }
        CHECK(tried > 100);
    }
}

void lampShadowsStayInPlace() {
    std::vector<Lamp> lamps;
    std::vector<uint32_t> all;
    const auto add = [&](Lamp lamp) {
        all.push_back(static_cast<uint32_t>(lamps.size()));
        lamps.push_back(lamp);
    };
    for (int i = 0; i < 4; ++i) add({.position = {static_cast<float>(i) * 10, 0, 0}, .shadow = i != 3});
    for (int i = 0; i < 5; ++i) add({.position = {static_cast<float>(i) * 10, 3, 0}, .angle = 1});
    LampShadows shadows;
    shadows.reset(24, 256);
    const auto layers = [&] { // por lâmpada; UINT32_MAX = sem sombra
        std::vector<uint32_t> result(lamps.size(), UINT32_MAX);
        std::vector<bool> used(24);
        for (const LampShadows::Chosen& chosen : shadows.chosen()) {
            result[chosen.lamp] = chosen.layer;
            for (uint32_t face = 0; face < chosen.faces; ++face) {
                CHECK(!used[chosen.layer + face]);
                used[chosen.layer + face] = true;
            }
        }
        return result;
    };
    shadows.choose({0, 0, 5}, lamps, all);
    const auto first = layers();
    CHECK(shadows.chosen().size() == 8 && first[3] == UINT32_MAX);

    // Só é redesenhada se algo mudar.
    CHECK(shadows.changed(first[0], 7) && !shadows.changed(first[0], 7) && shadows.changed(first[0], 8));
    shadows.choose({30, 0, 5}, lamps, all); // outra ordem de importância, mesmos lugares
    CHECK(layers() == first && !shadows.changed(first[0], 8));
    lamps[0].position.y += 1;
    shadows.choose({30, 0, 5}, lamps, all);
    CHECK(shadows.changed(layers()[0], 8) && layers()[1] == first[1]);

    // Fachos espalhados em blocos diferentes dão lugar a uma lâmpada para todos os lados.
    std::mt19937 random(9);
    for (int round = 0; round < 300; ++round) {
        std::vector<uint32_t> some;
        for (const uint32_t i : all)
            if (random() % 2) some.push_back(i);
        shadows.choose({static_cast<float>(random() % 40), 0, 5}, lamps, some);
        layers();
        size_t expected = 0;
        for (const uint32_t i : some) expected += lamps[i].shadow;
        CHECK(shadows.chosen().size() == expected);
    }
}

// Com mais lâmpadas que lugares, ficam as que mais aparecem, e a sombra enfraquece antes de sumir.
void lampShadowsFade() {
    std::vector<Lamp> lamps;
    std::vector<uint32_t> all;
    for (uint32_t i = 0; i < 40; ++i) {
        lamps.push_back({.position = {static_cast<float>(i) * 3, 0, 0}});
        all.push_back(i);
    }
    LampShadows shadows;
    shadows.reset(24, 256);
    std::vector<float> before(lamps.size());
    for (int step = 0; step < 2000; ++step) {
        shadows.choose({static_cast<float>(step) * 0.05f, 1, 2}, lamps, all);
        CHECK(!shadows.chosen().empty() && shadows.chosen().size() <= 4);
        std::vector<float> now(lamps.size());
        for (const LampShadows::Chosen& chosen : shadows.chosen()) now[chosen.lamp] = chosen.strength;
        if (step > 0)
            for (size_t i = 0; i < now.size(); ++i) CHECK(std::abs(now[i] - before[i]) < 0.25f);
        before = now;
    }
    shadows.reset(0, 256);
    shadows.choose({}, lamps, all);
    CHECK(shadows.chosen().empty());
}

// Uma lâmpada pintada usa dois lugares, entra aos poucos e só faz sombra se houver quem a tape.
void paintedLampShadows() {
    std::vector<Lamp> lamps;
    std::vector<uint32_t> all;
    for (uint32_t i = 0; i < 5; ++i) {
        lamps.push_back({.position = {static_cast<float>(i) * 3, 2, 0}, .painted = 0.1f});
        all.push_back(i);
    }
    LampShadows shadows;
    shadows.reset(24, 256); // duas pintadas
    const auto strengths = [&](std::vector<float> weights, float seconds) {
        shadows.choose({0, 1, 5}, lamps, all, {}, weights, seconds);
        std::map<uint32_t, float> result;
        std::vector<bool> used(24);
        std::map<uint32_t, int> parts;
        for (const LampShadows::Chosen& chosen : shadows.chosen()) {
            CHECK(chosen.part != LampShadows::Part::All && chosen.faces == LampShadows::kFaces);
            ++parts[chosen.lamp];
            result[chosen.lamp] = chosen.strength;
            for (uint32_t face = 0; face < chosen.faces; ++face) {
                CHECK(!used[chosen.layer + face]);
                used[chosen.layer + face] = true;
            }
        }
        for (const auto& [lamp, count] : parts) CHECK(count == 2);
        return result;
    };
    CHECK(strengths({}, 0.1f).empty() && strengths({0, 0, 0, 0, 0}, 0.1f).empty());
    auto now = strengths({0.5f, 0.4f, 0.1f, 0, 0}, 0.1f);
    CHECK(now.size() == 2 && now.contains(0) && now.contains(1) && now[0] > 0 && now[0] < 1);
    const float first = now[0];
    now = strengths({0.5f, 0.4f, 0.1f, 0, 0}, 0.1f);
    CHECK(now[0] > first);
    for (int i = 0; i < 20; ++i) now = strengths({0.5f, 0.4f, 0.1f, 0, 0}, 0.1f);
    CHECK(now[0] == 1 && now[1] == 1);
    CHECK(strengths({0.5f, 0.4f, 0.45f, 0, 0}, 0.1f).contains(1)); // quase igual: não troca
    now = strengths({0.5f, 0.4f, 0.9f, 0, 0}, 0.1f);
    CHECK(now.contains(2) && !now.contains(1) && now[2] < 1 && now[0] == 1);
}

// Placa simulada: guarda o que receberia e acusa desenho com endereço vazio, que travaria uma de verdade.
class FakeGpu final : public rhi::Device, private rhi::CommandList {
public:
    int draws = 0;
    int lampDraws = 0;
    int nullReads = 0;
    int patches = 0;     // de terreno, na tela
    int lampPatches = 0; // nas sombras de lâmpadas
    int blades = 0;      // triângulos de capim
    int sprites = 0;     // imagens e mapas de blocos
    int captured = 0;    // vistas de objetos em capturas
    int probeUpdates = 0; // sondas medidas ou esvaziadas
    int panoramas = 0;
    size_t updated = 0;  // bytes trocados em buffers
    int updates = 0;     // de texturas
    std::vector<uint32_t> paints; // de cada osso, em cada pose, no último desenho com partes pintadas
    std::vector<uint32_t> tints;  // idem, com partes de outra cor
    std::vector<uint32_t> weights; // os bits do peso de cada forma, em cada pose, no último desenho com formas
    uint32_t shapeCounts = 0;     // idem
    const Instance* objects = nullptr; // os do último desenho, até o próximo beginFrame()
    int buffers = 0;     // que existem
    int textures = 0;    // idem

    rhi::PipelineHandle createPipeline(const rhi::GraphicsPipelineDesc&) override { return {++last_}; }
    void setVsync(bool) override {}
    rhi::BufferHandle createBuffer(std::span<const std::byte>) override { return ++buffers, rhi::BufferHandle{++last_}; }
    rhi::GpuAddress address(rhi::BufferHandle buffer) const override { return buffer.id; }
    rhi::TextureHandle createDepthTarget(Extent2D, uint32_t, uint32_t) override { return {++last_}; }
    rhi::TextureHandle createColorTarget(Extent2D, rhi::Format, uint32_t) override { return {++last_}; }
    rhi::TextureHandle createTexture(const ImageData&, const rhi::TextureDesc&) override { return ++textures, rhi::TextureHandle{++last_}; }
    rhi::TextureHandle createTexture(const PackedImage&) override { return ++textures, rhi::TextureHandle{++last_}; }
    bool packedTextures() const override { return true; }
    void destroy(rhi::PipelineHandle) override {}
    void destroy(rhi::BufferHandle buffer) override { buffers -= buffer ? 1 : 0; }
    void destroy(rhi::TextureHandle texture) override { textures -= texture ? 1 : 0; } // os destinos também contam
    rhi::CommandList* beginFrame() override {
        memory_.clear();
        return this;
    }
    void endFrame() override {}
    void resize(Extent2D) override {}
    void waitIdle() override {}
    bool screenValues() const override { return true; }
    bool integratedGpu() const override { return false; }
    uint32_t validationErrors() const override { return 0; }

private:
    Extent2D screenSize() const override { return {1280, 720}; }
    rhi::Transient allocate(size_t size) override {
        auto& block = memory_.emplace_back(std::max<size_t>(size, 1));
        return {block.data(), reinterpret_cast<uintptr_t>(block.data())};
    }
    void transition(rhi::TextureHandle, rhi::TextureState) override {}
    void updateBuffer(rhi::BufferHandle, size_t, std::span<const std::byte> data) override { updated += data.size(); }
    void updateTexture(rhi::TextureHandle, uint32_t, uint32_t, const ImageData&) override { ++updates; }
    void beginPass(const rhi::PassDesc& pass) override { depthOnly_ = !pass.background; }
    void endPass() override {}
    void setScissor(const rhi::Rect&) override {}
    void setPipeline(rhi::PipelineHandle) override {}
    void setIndexBuffer(rhi::BufferHandle) override {}
    void setMirrored(bool) override {}
    void pushConstants(std::span<const std::byte> data) override { push_.assign(data.begin(), data.end()); }
    void draw(uint32_t count) override {
        if (push_.size() == kGrass) blades += static_cast<int>(count / 3);
        if (push_.size() == kSprites) sprites += static_cast<int>(count / 6);
        if (push_.size() != kSurroundings) return;
        if (count == 3) panoramas += last32() == 0; // o nível, no fim
        else probeUpdates += static_cast<int>(count / 6);
    }
    void drawIndexed(uint32_t, uint32_t instances) override { // PushConstants e FrameData de renderer.cpp
        ++draws;
        if (push_.size() == kGround) {
            uint32_t which = 0;
            std::memcpy(&which, push_.data() + 24, sizeof(which));
            uint64_t captures = 0;
            std::memcpy(&captures, push_.data() + 32, sizeof(captures));
            if (captures != 0) return;
            if (!depthOnly_) patches += static_cast<int>(instances);
            else if (which > kSunMaps) lampPatches += static_cast<int>(instances);
            return;
        }
        std::array<uint64_t, 4> pointers;
        std::memcpy(pointers.data(), push_.data(), sizeof(pointers));
        for (const uint64_t pointer : pointers) nullReads += pointer == 0;
        uint32_t matrix = 0;
        std::memcpy(&matrix, push_.data() + sizeof(pointers), sizeof(matrix));
        if (pointers[0] == 0) return;
        objects = reinterpret_cast<const Instance*>(static_cast<uintptr_t>(pointers[2]));
        uint64_t captures = 0;
        std::memcpy(&captures, push_.data() + 56, sizeof(captures));
        if (captures != 0) capture(pointers[3], captures, instances);
        const auto pointer = [&](size_t offset) {
            uint64_t value = 0;
            std::memcpy(&value, push_.data() + offset, sizeof(value));
            return value;
        };
        if (pointer(64) != 0) paints = sent(pointer(64));
        if (push_.size() == kScene) {
            if (pointer(96) != 0) tints = sent(pointer(96));
            if (pointer(88) != 0) weights = sent(pointer(88));
            if (pointer(88) != 0) std::memcpy(&shapeCounts, push_.data() + 76, sizeof(shapeCounts));
        }
        const auto* frame = reinterpret_cast<const std::byte*>(static_cast<uintptr_t>(pointers[0]));
        std::array<uint64_t, 4> lamps; // lamps, lampCells, lampEntries e lampShadowViewProjection
        std::memcpy(lamps.data(), frame + 6 * 64 + 12 * 16 + 32, sizeof(lamps));
        uint32_t lampCount = 0;
        std::memcpy(&lampCount, frame + 6 * 64 + 12 * 16 + 28, sizeof(lampCount));
        if (lampCount > 0) nullReads += std::ranges::count(lamps, 0u) > 0;
        if (depthOnly_ && matrix > kSunMaps) {
            ++lampDraws;
            nullReads += lamps[3] == 0;
        }
    }

    static constexpr size_t kScene = 104;              // PushConstants de renderer.cpp
    static constexpr size_t kGround = 40, kGrass = 64; // PatchConstants e GrassConstants de terrain_pass.cpp
    static constexpr size_t kSprites = 24;             // SpriteConstants de sprite_pass.cpp
    static constexpr size_t kSurroundings = 32;        // SurroundingsPush de surroundings_pass.cpp

    std::vector<uint32_t> sent(uint64_t address) const { // tudo o que foi mandado naquele bloco
        for (const auto& block : memory_)
            if (reinterpret_cast<uintptr_t>(block.data()) == address) {
                std::vector<uint32_t> list(block.size() / sizeof(uint32_t));
                std::memcpy(list.data(), block.data(), list.size() * sizeof(uint32_t));
                return list;
            }
        return {};
    }
    uint32_t last32() const {
        uint32_t value = 0;
        std::memcpy(&value, push_.data() + push_.size() - sizeof(value), sizeof(value));
        return value;
    }
    void capture(uint64_t visible, uint64_t captures, uint32_t count) {
        captured += static_cast<int>(count);
        const auto* list = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(visible));
        const auto* faces = reinterpret_cast<const CaptureFace*>(static_cast<uintptr_t>(captures));
        for (uint32_t i = 0; i < count; ++i) {
            const CaptureFace& face = faces[list[i] >> SurroundingsPass::kViewShift];
            nullReads += face.face != (list[i] >> SurroundingsPass::kViewShift) % 6 || (face.lampCount > 0 && face.lamps == 0);
        }
    }

    uint32_t last_ = 0;
    bool depthOnly_ = false;
    std::vector<std::byte> push_;
    std::deque<std::vector<std::byte>> memory_;
};

void writeShaders(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    for (const char* name : {"scene", "sky", "depth", "particles", "post", "occlusion", "terrain", "grass", "sprites", "capture", "surroundings"})
        std::ofstream(folder / (std::string(name) + ".spv")) << "vazio";
}

// A cópia de um terreno na GPU nasce no primeiro uso, acompanha as mudanças e some depois de um tempo sem aparecer.
void terrains() {
    const std::filesystem::path shaders = "renderer_tests_terrain";
    writeShaders(shaders);
    FakeGpu gpu;
    {
        Renderer renderer(gpu, shaders);
        TerrainData data(256, 1);
        data.plants(128, 118)[1] = 200;
        data.changed(data.whole());
        const GrassLook grass{.channel = 1};
        const TerrainBatch batch{.data = &data, .grass = std::span(&grass, 1)};
        const Lamp lamp{.position = {0, 3, -10}, .range = 6};
        const Camera camera{.position = {0, 5, 0}};
        const auto frame = [&](bool shown) {
            const FakeGpu before = gpu;
            const RenderStats stats = renderer.render(*gpu.beginFrame(), {.camera = camera, .lamps = std::span(&lamp, 1),
                                                                         .terrains = std::span(&batch, shown ? 1 : 0)});
            CHECK(static_cast<int>(stats.patches) == gpu.patches - before.patches);
            return before;
        };
        FakeGpu before = frame(false);
        CHECK(gpu.patches == 0);
        frame(false);
        before = frame(true);
        CHECK(gpu.buffers == before.buffers + 2 && gpu.textures == before.textures + 2);
        const int patches = gpu.patches;
        CHECK(patches > 10 && patches < 256 && gpu.lampPatches > 0 && gpu.blades > 0);
        const int lampPatches = gpu.lampPatches;
        frame(true);
        CHECK(gpu.lampPatches == lampPatches && gpu.updated == 0); // nada mudou
        data.height(128, 120) = 2;
        data.changed({128, 120, 129, 121});
        frame(true);
        CHECK(gpu.lampPatches > lampPatches && gpu.updated == 257 * 4 * 2 && gpu.updates == 0);
        data.changed({128, 120, 129, 121});
        frame(true);
        CHECK(gpu.updates == 2);
        before = gpu;
        for (int i = 0; i < 400; ++i) frame(false);
        CHECK(gpu.buffers == before.buffers - 2 && gpu.textures == before.textures - 2);
    }
    CHECK(gpu.buffers == 0);
    std::filesystem::remove_all(shaders);
}

// A luz pintada: um mapa com o cenário, feito uma vez, e outro com quem se move, refeito quando ele anda. Sem ninguém, nenhum.
void paintedLight() {
    const std::filesystem::path shaders = "renderer_tests_painted";
    writeShaders(shaders);
    FakeGpu gpu;
    {
        Renderer renderer(gpu, shaders);
        const MeshHandle cube = renderer.createMesh(makeCube());
        std::array<Instance, 2> things{Instance{.position = {0, 0, -5}, .scale = {8, 0.1f, 8}, .glow = 1}, Instance{.position = {0, 1, -5}}};
        const Lamp lamp{.position = {0, 3, -5}, .range = 14, .painted = 0.1f, .size = 0.1f};
        float time = 0;
        const auto frame = [&](size_t count) {
            const Batch batch{.mesh = cube, .instances = std::span(things).first(count)};
            const int before = gpu.lampDraws;
            renderer.render(*gpu.beginFrame(), {.camera = {.position = {0, 2, 0}}, .batches = std::span(&batch, 1), .lamps = std::span(&lamp, 1), .time = time += 0.016f});
            return gpu.lampDraws - before;
        };
        CHECK(frame(1) == 0);
        const int both = frame(2);
        CHECK(both >= 2);
        CHECK(frame(2) == 0); // nada mudou
        things[1].position.x += 0.5f;
        const int moved = frame(2);
        CHECK(moved > 0 && moved < both); // o cenário não é refeito
        things[1].glow = 1; // com luz própria, passa a ser cenário
        CHECK(frame(2) == 0);
    }
    CHECK(gpu.nullReads == 0);
    std::filesystem::remove_all(shaders);
}

// Uma câmera reta vê as medidas pedidas, e nada diminui com a distância.
void flatCamera() {
    const auto project = [](const Camera& camera, Vec3 point) {
        const Vec4 clip = camera.projection(kAspect) * camera.view() * toVec4(point, 1);
        return Vec3{clip.x / clip.w, clip.y / clip.w, clip.z / clip.w};
    };
    const Vec3 center{30, -4, 2};
    const Camera side = Camera::flat(center, 10);
    CHECK(side.isFlat() && length(side.watched() - center) < 0.001f && std::abs(side.distanceTo(center + Vec3{8, 3, -7}) - 7) < 0.01f);
    for (const float depth : {-20.0f, 0.0f, 20.0f}) {
        const Vec3 top = project(side, center + Vec3{0, 5, depth}), right = project(side, center + Vec3{5 * kAspect, 0, depth});
        CHECK(std::abs(std::abs(top.y) - 1) < 0.005f && std::abs(right.x - 1) < 0.005f && std::abs(right.y) < 0.001f);
    }
    CHECK(project(side, center + Vec3{0, 0, 1}).z > project(side, center).z); // mais perto

    // Reto para baixo: o alto da tela é -Z.
    const Camera above = Camera::flat(center, 10, 0, radians(-90));
    const Vec3 far = project(above, center + Vec3{0, 0, -5}), right = project(above, center + Vec3{5, 0, 0});
    CHECK(std::abs(std::abs(far.y) - 1) < 0.005f && std::abs(far.x) < 0.001f && std::abs(right.x - 1 / kAspect) < 0.005f);
    const Camera sideways = Camera::flat(center, 10, 0, 0);
    CHECK(far.y * project(sideways, center + Vec3{0, 5, 0}).y > 0);

    const Vec3 toSun = normalize(Vec3{0.4f, 0.8f, 0.3f});
    const auto cascades = computeCascades(side, kAspect, toSun, 200, 2048);
    for (const float depth : {-90.0f, -20.0f, 0.0f, 60.0f, 90.0f})
        for (const float x : {-8.0f, 8.0f}) {
            const Vec3 point = center + Vec3{x, 4, depth};
            const float away = dot(point - side.position, side.forward());
            const auto cascade = std::ranges::find_if(cascades, [&](const Cascade& one) { return away <= one.farDepth; });
            CHECK(cascade != cascades.end());
            const Vec4 p = cascade->viewProjection * toVec4(point, 1);
            CHECK(std::abs(p.x) <= 1 && std::abs(p.y) <= 1 && p.z >= 0 && p.z <= 1);
        }
}

// Mapas de blocos sobem para a GPU uma vez, e só o que está à vista é desenhado.
void sprites() {
    const std::filesystem::path shaders = "renderer_tests_sprites";
    writeShaders(shaders);
    FakeGpu gpu;
    {
        Renderer renderer(gpu, shaders);
        std::vector<uint16_t> cells(15, 1);
        std::vector<SpriteDraw> draws{{.position = {0, 0, 0}, .texture = 1},
                                      {.position = {3, 0, 0}, .texture = 1, .layer = 3},
                                      {.position = {90, 0, 0}, .texture = 1},                              // fora da tela
                                      {.position = {0, 0, 0}, .texture = 0},                               // só a cor
                                      {.position = {0, 0, -1}, .texture = 1, .color = {255, 255, 255, 0}}, // invisível
                                      {.position = {1, 0, -1}, .width = 5, .height = 3, .texture = 1, .repeatX = 5, .repeatY = 3, .grid = {cells, 7}}};
        const Camera camera = Camera::flat({}, 10);
        const auto frame = [&](std::span<const SpriteDraw> shown) {
            const int before = gpu.sprites;
            const RenderStats stats = renderer.render(*gpu.beginFrame(), {.camera = camera, .sprites = shown});
            CHECK(static_cast<int>(stats.sprites) == gpu.sprites - before);
            return stats.sprites;
        };
        CHECK(frame({}) == 0);
        const int buffers = gpu.buffers;
        CHECK(frame(draws) == 4 && gpu.buffers == buffers + 1);
        CHECK(frame(draws) == 4 && gpu.buffers == buffers + 1);
        draws.back().grid.revision = 8;
        frame(draws);
        CHECK(gpu.buffers == buffers + 2);
        for (int i = 0; i < 200; ++i) frame(draws);
        CHECK(gpu.buffers == buffers + 1); // a cópia antiga sumiu
    }
    CHECK(gpu.buffers == 0);
    std::filesystem::remove_all(shaders);
}

// Uma lâmpada sozinha em cada lugar em volta da imagem, inclusive nas quinas, onde os testes de visibilidade discordam.
void noNullPointers() {
    const std::filesystem::path shaders = "renderer_tests_files";
    writeShaders(shaders);
    FakeGpu gpu;
    Renderer renderer(gpu, shaders, {.indirectLight = false, .reflections = 0});
    const MeshHandle cube = renderer.createMesh(makeCube());
    std::mt19937 random(5);
    std::uniform_real_distribution<float> place(-1, 1);
    int corners = 0;
    for (int i = 0; i < 20000; ++i) {
        const Vec3 at{place(random) * 40, place(random) * 25, place(random) * 40};
        const Lamp lamp{.position = at, .range = 6};
        const Instance box{.position = at + Vec3{0, -2, 0}};
        const Batch batch{cube, std::span(&box, 1)};
        const int before = gpu.lampDraws;
        const RenderStats stats = renderer.render(*gpu.beginFrame(), {.batches = std::span(&batch, 1), .lamps = std::span(&lamp, 1)});
        const std::array sphere{Vec4{at.x, at.y, at.z, lamp.range}};
        uint32_t visible = 0;
        corners += stats.lamps == 0 && cull(sphere, cameraPlanes(Camera{}.projection(1280.0f / 720) * Camera{}.view()), &visible) > 0;
        if (stats.lamps == 0) CHECK(gpu.lampDraws == before); // sombra que ninguém vê
    }
    CHECK(corners > 0 && gpu.lampDraws > 1000);
    CHECK(gpu.nullReads == 0);
    std::filesystem::remove_all(shaders);
}

// A grade anda com a câmera sem perder o que já foi medido, e mede primeiro o que falta e o que está perto.
void probesFollow() {
    LightProbes probes;
    Vec3 eye{3, 2, -5};
    probes.move(eye);
    CHECK(probes.cleared().size() == LightProbes::kCount && !probes.settled());
    probes.move(eye + Vec3{0.1f, 0, 0});
    CHECK(probes.cleared().empty());
    const auto turns = probes.next(eye, 32);
    CHECK(turns.size() == 32);
    for (const LightProbes::Turn& turn : turns) {
        CHECK(turn.blend == 1 && turn.slot < LightProbes::kCount);
        CHECK(length(turn.position - eye) < LightProbes::kSpacing[turn.slot / LightProbes::kPerLevel] * 3);
    }
    const auto measure = [&](int times) {
        for (int i = 0; i < times; ++i)
            for (const LightProbes::Turn& turn : probes.next(eye, 256)) probes.measured(turn);
    };
    constexpr int kLap = LightProbes::kCount / 256;
    measure(kLap);
    CHECK(!probes.settled());
    measure(2 * kLap + 1); // três voltas em todas
    CHECK(probes.settled() && probes.next(eye, 1)[0].blend < 1);

    // Um passo na grade fina troca uma fatia dela; o resto continua valendo.
    eye.x += LightProbes::kSpacing[0];
    probes.move(eye);
    constexpr size_t kSlice = LightProbes::kHeight * LightProbes::kWidth;
    CHECK(probes.cleared().size() == kSlice || probes.cleared().size() == 2 * kSlice);
    CHECK(probes.next(eye, 1)[0].slot == probes.cleared()[0] || !probes.settled());
    std::vector<bool> cleared(LightProbes::kCount);
    for (const uint32_t slot : probes.cleared()) cleared[slot] = true;
    for (const LightProbes::Turn& turn : probes.next(eye, static_cast<uint32_t>(kSlice))) CHECK(cleared[turn.slot]);
    measure(12);
    CHECK(probes.settled());

    // Com tudo certo, ninguém fica esquecido.
    std::vector<int> visits(LightProbes::kCount);
    for (int i = 0; i < 4000; ++i)
        for (const LightProbes::Turn& turn : probes.next(eye, 16)) {
            ++visits[turn.slot];
            probes.measured(turn);
        }
    CHECK(std::ranges::min(visits) > 0);
    probes.refresh();
    CHECK(!probes.settled() && probes.cleared().size() < LightProbes::kCount);
    probes.forget();
    probes.move(eye);
    CHECK(probes.cleared().size() == LightProbes::kCount);

    // Na memória, cada ponto à vista da grade tem o seu lugar, inclusive nos negativos.
    std::vector<bool> used(LightProbes::kPerLevel);
    for (int32_t z = -9; z < 7; ++z)
        for (int32_t y = -3; y < 5; ++y)
            for (int32_t x = -20; x < -4; ++x) {
                const uint32_t slot = LightProbes::slotOf(0, x, y, z);
                CHECK(slot < used.size() && !used[slot]);
                used[slot] = true;
            }
}

// As faces marcadas contêm a esfera inteira, sem exagero.
void captureFaces() {
    std::mt19937 random(11);
    std::uniform_real_distribution<float> place(-1, 1);
    int faces = 0;
    for (int i = 0; i < 2000; ++i) {
        const Vec3 center{place(random) * 10, place(random) * 10, place(random) * 10};
        const float radius = 0.2f + std::abs(place(random));
        const uint32_t touched = facesTouched(center, radius);
        for (uint32_t bits = touched; bits != 0; bits &= bits - 1) ++faces;
        for (int j = 0; j < 20; ++j) {
            const Vec3 ray{place(random), place(random), place(random)};
            const Vec3 point = center + ray * (radius / std::max(length(ray), 1.0f));
            CHECK(touched >> faceTowards(point) & 1);
        }
    }
    CHECK(faces < 2000 * 2);
    CHECK(facesTouched({0, 0, 0}, 1) == 63 && facesTouched({5, 0, 0}, 1) == 1 && facesTouched({0, 0, -5}, 1) == 32);

    // As vistas cobrem a imagem sem se sobrepor.
    float area = 0;
    for (uint32_t probe = 0; probe < SurroundingsPass::kMaxProbes; ++probe)
        for (uint32_t face = 0; face < 6; ++face) {
            const CaptureFace view = SurroundingsPass::probeFace(probe, face);
            CHECK(std::abs(view.offset[0]) + view.scale[0] < 1.0001f && std::abs(view.offset[1]) + view.scale[1] < 1.0001f);
            area += view.scale[0] * view.scale[1];
        }
    CHECK(std::abs(area - 1) < 0.001f);
}

// O mapa largo cobre tudo em volta do ponto, para qualquer lado.
void wideShadowCovers() {
    const Vec3 center{12, 3, -40};
    const Cascade wide = wideCascade(center, 50, normalize(Vec3{0.4f, 0.8f, 0.3f}), 1024);
    for (const Vec3 way : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}, Vec3{0, 1, 0}, Vec3{0, -1, 0}}) {
        const Vec4 p = wide.viewProjection * toVec4(center + way * 49, 1);
        CHECK(std::abs(p.x) <= 1 && std::abs(p.y) <= 1 && p.z >= 0 && p.z <= 1);
    }
}

// As lâmpadas fora da vista só ganham sombra se sobrar lugar.
void unseenLampsWait() {
    const std::vector<Lamp> lamps{{.position = {0, 0, -8}}, {.position = {0, 0, 4}}};
    LampShadows shadows;
    shadows.reset(6, 256);
    shadows.choose({}, lamps, std::vector<uint32_t>{0}, std::vector<uint32_t>{1});
    CHECK(shadows.chosen().size() == 1 && shadows.chosen()[0].lamp == 0);
    shadows.reset(12, 256);
    shadows.choose({}, lamps, std::vector<uint32_t>{0}, std::vector<uint32_t>{1});
    CHECK(shadows.chosen().size() == 2);
}

// A captura só acontece quando serve: sondas de tempos em tempos, panorama com algo liso à vista.
void surroundings() {
    const std::filesystem::path shaders = "renderer_tests_surroundings";
    writeShaders(shaders);
    FakeGpu gpu;
    {
        Renderer renderer(gpu, shaders);
        const MeshHandle cube = renderer.createMesh(makeCube());
        std::array boxes{Instance{.position = {0, 0, -5}}, Instance{.position = {0, 0, 5}}};
        const Batch batch{cube, boxes};
        const Lamp behind{.position = {0, 2, 6}};
        Environment environment;
        const auto frame = [&](uint32_t scene = 0) {
            const FakeGpu before = gpu;
            renderer.render(*gpu.beginFrame(), {.environment = environment, .batches = std::span(&batch, 1), .lamps = std::span(&behind, 1), .scene = scene});
            CHECK(gpu.nullReads == 0);
            return std::array{gpu.captured - before.captured, gpu.probeUpdates - before.probeUpdates, gpu.panoramas - before.panoramas};
        };
        const auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); };
        // Cada mudança passa pelas duas imagens das sondas.
        const auto first = frame();
        CHECK(first[0] > 0 && first[1] == 2 * static_cast<int>(LightProbes::kCount + SurroundingsPass::kMaxProbes) && first[2] == 0);
        CHECK(gpu.lampDraws > 0); // a lâmpada fora da vista também precisa de sombra
        pause();
        CHECK(frame()[1] == 2 * static_cast<int>(SurroundingsPass::kMaxProbes));
        boxes[1].surface = Instance::packSurface(0.1f, 1); // liso, mas atrás da câmera
        pause();
        CHECK(frame()[2] == 0);
        boxes[0].surface = Instance::packSurface(0.1f, 1);
        CHECK(frame()[2] == 1); // sem esperar a vez
        pause();
        CHECK(frame(1)[1] >= 2 * static_cast<int>(LightProbes::kCount)); // outra cena: tudo de novo
        environment.indirect = 0;
        pause();
        CHECK(frame(1)[1] == 0);
        renderer.setOptions(graphicsOptions(Quality::Low));
        pause();
        CHECK((frame(1) == std::array{0, 0, 0}));
    }
    std::filesystem::remove_all(shaders);
}

} // namespace

// O que aparece no meio do jogo é lido em segundo plano, e o que fica sem uso sai da memória.
void loadingLater() {
    const std::filesystem::path shaders = "renderer_tests_later";
    writeShaders(shaders);
    {
        FakeGpu gpu;
        SceneRenderer renderer(gpu, shaders, DEMO_ASSETS, {.indirectLight = false, .reflections = 0});
        World world;
        const auto add = [&](const char* model, const char* image) {
            const Entity entity = world.create();
            world.add<Transform>(entity);
            world.add<Model>(entity, {.asset = StringId(model), .texture = StringId(image)});
            return entity;
        };
        const auto frame = [&](float seconds) {
            renderer.animate(world, seconds);
            return renderer.render(*gpu.beginFrame(), Camera{.position = {0, 0, 10}}, SceneSettings{}, world).instances;
        };
        const auto finish = [&] {
            for (int i = 0; i < 3000 && renderer.loading() > 0; ++i) {
                frame(0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return renderer.loading() == 0;
        };
        add("cube", "");
        const Entity vase = add("models/vase.glb", "");
        const uint32_t start = frame(0.1f); // começo da cena: tudo na hora
        CHECK(renderer.loading() == 0 && start >= 2);
        frame(1);
        const int meshes = gpu.buffers, images = gpu.textures;

        const Entity person = add("models/person.glb", "textures/crate.png");
        const Entity broken = add("models/nada.glb", "");
        CHECK(renderer.rig(StringId("models/person.glb")) == nullptr);
        CHECK(frame(0.1f) == start && renderer.loading() == 3); // ainda não aparecem
        CHECK(finish());
        CHECK(frame(0.1f) > start + 1 && renderer.rig(StringId("models/person.glb")) != nullptr);
        CHECK(gpu.buffers > meshes && gpu.textures > images);

        world.destroy(person);
        world.destroy(broken);
        for (int i = 0; i < 50; ++i) frame(1);
        CHECK(gpu.textures > images); // ainda pode voltar
        for (int i = 0; i < 15; ++i) frame(1);
        CHECK(gpu.buffers == meshes && gpu.textures == images && frame(0.1f) == start);

        add("models/person.glb", "textures/crate.png"); // volta, no lugar das malhas que saíram
        frame(0.1f);
        CHECK(finish() && frame(0.1f) > start && gpu.nullReads == 0);
        world.destroy(vase);

        // Outra cena: de novo na hora, até o que já tinha sido pedido.
        add("models/rock.glb", "textures/rock.png");
        frame(0.1f);
        add("models/tree.glb", "");
        frame(0.1f);
        renderer.animate(world, 0.1f, nullptr, 1);
        renderer.render(*gpu.beginFrame(), Camera{.position = {0, 0, 10}}, SceneSettings{}, world);
        CHECK(renderer.loading() == 0);
    }
    std::filesystem::remove_all(shaders);
}

// Model::paint manda uma cor para os ossos das partes pedidas; quem não a usa não manda nada.
void paintedParts() {
    const std::filesystem::path shaders = "renderer_tests_paint";
    writeShaders(shaders);
    {
        FakeGpu gpu;
        SceneRenderer renderer(gpu, shaders, DEMO_ASSETS, {.indirectLight = false, .reflections = 0});
        World world;
        const Entity person = world.create();
        world.add<Transform>(person);
        world.add<Model>(person, {.asset = StringId("models/person.glb")});
        const auto count = [&](const char* paint, uint32_t color) {
            world.get<Model>(person).paint = StringId(paint);
            gpu.paints.clear();
            renderer.animate(world, 0.1f);
            renderer.render(*gpu.beginFrame(), Camera{.position = {0, 0, 10}}, SceneSettings{}, world);
            return std::ranges::count(gpu.paints, color);
        };
        const uint32_t red = Color8{0x60, 0, 0}.packed(), dark = Color8{0x10, 0x20, 0x30}.packed();
        CHECK(count("", red) == 0 && gpu.paints.empty());
        const Rig* rig = renderer.rig(StringId("models/person.glb"));
        CHECK(rig != nullptr);
        if (!rig) return;
        const auto all = static_cast<std::ptrdiff_t>(rig->bones.size());
        const auto hand = std::ranges::count(rig->bones, static_cast<uint32_t>(rig->findNode(StringId("HandL"))), &Bone::node);
        CHECK(hand > 0 && count("HandL=#600000", red) == hand);
        CHECK(count("*=#102030, HandL = #600000", dark) == all - hand);
        CHECK(count("HandL=#600000,*=#102030", red) == 0);
        CHECK(count("HandL,Head=vermelho,Nada=#600000,=,HandL=#60000", red) == 0); // mal escrito fica de fora
        CHECK(count("", dark) == 0 && gpu.paints.empty() && gpu.nullReads == 0);
    }
    std::filesystem::remove_all(shaders);
}

// A textura corre na velocidade pedida, para onde está quando ela vira zero e não faz a sombra ser desenhada de novo.
void flowingTextures() {
    const std::filesystem::path shaders = "renderer_tests_flow";
    writeShaders(shaders);
    {
        FakeGpu gpu;
        SceneRenderer renderer(gpu, shaders, DEMO_ASSETS, {.indirectLight = false, .reflections = 0});
        World world;
        const Entity lamp = world.create();
        world.add<Transform>(lamp, {.position = {0, 3, 0}});
        world.add<Light>(lamp);
        const auto add = [&] {
            const Entity entity = world.create();
            world.add<Transform>(entity);
            world.add<Model>(entity);
            return entity;
        };
        Entity water = add();
        const auto frame = [&](float seconds) {
            renderer.animate(world, seconds);
            renderer.render(*gpu.beginFrame(), Camera{.position = {0, 0, 10}}, SceneSettings{}, world);
            return gpu.objects ? gpu.objects->shift : UINT32_MAX;
        };
        const auto at = [](float x, float y) { return Instance::packShift(x, y); };
        CHECK(frame(1) == 0);
        world.add<Material>(water);
        CHECK(frame(1) == 0 && gpu.lampDraws > 0);
        const int shadows = gpu.lampDraws;
        world.get<Material>(water).flowX = 0.5f;
        CHECK(frame(0.5f) == at(0.25f, 0) && frame(0) == at(0.25f, 0));
        world.add<Material>(water, {.flowX = -0.5f, .flowY = 1.5f});
        CHECK(frame(1) == at(0.75f, 0.5f)); // dá a volta, para os dois lados
        world.add<Material>(water);
        CHECK(frame(1) == at(0.75f, 0.5f) && gpu.lampDraws == shadows);
        world.get<Material>(water).opacity = 0.5f;
        CHECK(frame(1) == at(0.75f, 0.5f));
        world.get<Material>(water).flowX = std::numeric_limits<float>::infinity();
        CHECK(frame(1) == at(0, 0.5f));
        world.destroy(water);
        water = add(); // no lugar da outra
        world.add<Material>(water, {.flowY = 0.25f});
        CHECK(frame(1) == at(0, 0.25f) && gpu.nullReads == 0);
    }
    std::filesystem::remove_all(shaders);
}

// Uma cor por parte vai para os ossos dela, e uma pose de script é medida: o corpo não some quando sai do lugar que o arquivo diz.
void tintedAndPosed() {
    const std::filesystem::path shaders = "renderer_tests_tint";
    writeShaders(shaders);
    {
        FakeGpu gpu;
        SceneRenderer renderer(gpu, shaders, DEMO_ASSETS, {.indirectLight = false, .reflections = 0});
        World world;
        const Entity person = world.create();
        world.add<Transform>(person);
        world.add<Model>(person, {.asset = StringId("models/person.glb")});
        const auto shown = [&](float x) {
            renderer.animate(world, 0.1f);
            return renderer.render(*gpu.beginFrame(), Camera{.position = {x, 0, 10}}, SceneSettings{}, world).visible;
        };
        CHECK(shown(0) > 0 && gpu.tints.empty() && shown(500) == 0);
        const Rig* rig = renderer.rig(StringId("models/person.glb"));
        CHECK(rig != nullptr);
        if (!rig) return;
        const auto hand = static_cast<uint32_t>(rig->findNode(StringId("HandL")));
        std::vector<uint32_t> colors(rig->nodes.size(), kNoTint);
        colors[hand] = 0x804020;
        world.add<ScriptTints>(person, {Blob(packTints(colors))});
        shown(0);
        const uint32_t brown = Color8{0x80, 0x40, 0x20}.packed(), white = Color8{}.packed();
        CHECK(std::ranges::count(gpu.tints, brown) == std::ranges::count(rig->bones, hand, &Bone::node) && gpu.tints.size() == 2 * rig->bones.size());
        CHECK(std::ranges::count(gpu.tints, white) + std::ranges::count(gpu.tints, brown) == static_cast<std::ptrdiff_t>(gpu.tints.size()) && gpu.paints.empty());

        std::vector<float> numbers;
        for (size_t i = 0; i < rig->nodes.size(); ++i) numbers.insert(numbers.end(), {0, 0, 0, 1, 500, 0, 0});
        world.add<ScriptPose>(person, {.parts = Blob(packPose(numbers, rig->nodes.size()))});
        CHECK(shown(500) > 0 && gpu.nullReads == 0);
    }
    std::filesystem::remove_all(shaders);
}

// As formas de um modelo: os pesos do arquivo valem para quem não diz nada, e os de cada entidade vão com a pose dela.
void shapedModel() {
    const std::filesystem::path shaders = "renderer_tests_shapes", assets = shaders / "assets";
    writeShaders(shaders);
    std::filesystem::create_directories(assets);
    {
        ByteWriter binary; // um triângulo, e quanto ele muda em cada forma
        for (const float value : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 300.f, 0.f, 0.f}) binary.f32(value);
        std::string json = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"name":"Face","mesh":0}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0},"targets":[{"POSITION":1},{"POSITION":2}]}],"weights":[0.5,0]}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC3"}],
            "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36},{"buffer":0,"byteOffset":72,"byteLength":36}]})";
        while (json.size() % 4) json += ' ';
        ByteWriter out;
        for (const size_t value : {size_t{0x46546C67}, size_t{2}, 28 + json.size() + binary.size(), json.size(), size_t{0x4E4F534A}}) out.u32(static_cast<uint32_t>(value));
        out.bytes(std::as_bytes(std::span(json)));
        out.u32(static_cast<uint32_t>(binary.size()));
        out.u32(0x004E4942);
        out.bytes(binary.data());
        std::ofstream(assets / "face.glb", std::ios::binary).write(reinterpret_cast<const char*>(out.data().data()), static_cast<std::streamsize>(out.size()));

        FakeGpu gpu;
        SceneRenderer renderer(gpu, shaders, assets, {.indirectLight = false, .reflections = 0});
        World world;
        const Entity still = world.create(), face = world.create();
        for (const Entity entity : {still, face}) {
            world.add<Transform>(entity);
            world.add<Model>(entity, {.asset = StringId("face.glb")});
        }
        const auto shown = [&](float x) {
            renderer.animate(world, 0.1f);
            return renderer.render(*gpu.beginFrame(), Camera{.position = {x, 0, 10}}, SceneSettings{}, world).visible;
        };
        const auto weight = [&](size_t i) { return i < gpu.weights.size() ? std::bit_cast<float>(gpu.weights[i]) : -1.0f; };
        CHECK(shown(0) == 2 && gpu.shapeCounts == (2 | 2 << 16) && gpu.weights.size() == 2 && weight(0) == 0.5f && weight(1) == 0);
        world.add<ScriptShapes>(face, {.weights = Blob(packShapes(std::vector<float>{0, 1}, 2))});
        CHECK(shown(0) == 2 && gpu.weights.size() == 4 && weight(0) == 0.5f && weight(2) == 0 && weight(3) == 1);
        CHECK(shown(300) == 1); // a forma a levou até lá
        world.remove<ScriptShapes>(face);
        CHECK(shown(300) == 0 && gpu.nullReads == 0);
    }
    std::filesystem::remove_all(shaders);
}

int main() {
    flowingTextures();
    paintedParts();
    tintedAndPosed();
    shapedModel();
    probesFollow();
    captureFaces();
    wideShadowCovers();
    unseenLampsWait();
    surroundings();
    noNullPointers();
    loadingLater();
    terrains();
    flatCamera();
    sprites();
    lampFacesCoverTheLight();
    lampShadowsStayInPlace();
    lampShadowsFade();
    paintedLampShadows();
    paintedLight();
    lampsReachTheirPixels();
    cameraCulling();
    rayMatchesProjection();
    shadowCulling();
    cascadesCoverView();
    cascadesAreStable();
    return testResult();
}
