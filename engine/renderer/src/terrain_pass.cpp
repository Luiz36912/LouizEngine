#include "terrain_pass.h"

#include "surroundings_pass.h"

#include "lamp_shadows.h"
#include "light_probes.h"

#include <engine/core/file.h>
#include <engine/core/image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

constexpr uint32_t kPatch = TerrainData::kBlock;
constexpr uint32_t kIndexCount = kPatch * kPatch * 6;
constexpr uint32_t kIdleFrames = 300; // até liberar a memória de um terreno que sumiu
constexpr float kGrassPatch = 8;
constexpr uint32_t kMaxBlades = 8192; // por pedaço de capim

// Mesmo layout em shaders/terrain.slangh.
struct TerrainInfo {
    Vec3 origin;
    float cell = 1;
    rhi::GpuAddress heights = 0;
    rhi::GpuAddress plants = 0;
    uint32_t side = 0;
    float detail = 0;
    uint32_t normals = 0;
    uint32_t ground = 0;
    float tile = 1;
    float roughness = 1;
    uint32_t cliff = 0;
    float cliffAngle = 0;
    struct Layer {
        uint32_t color = 0;
        uint32_t texture = 0;
        uint32_t normalMap = 0;
        uint32_t reserved = 0;
    } layers[TerrainData::kChannels];
};
static_assert(sizeof(TerrainInfo) == 128);

struct PatchConstants { // shaders/terrain.slang
    rhi::GpuAddress frame = 0;
    rhi::GpuAddress terrain = 0;
    rhi::GpuAddress patches = 0;
    uint32_t matrix = 0;
    uint32_t reserved = 0;
    rhi::GpuAddress captures = 0;
};

struct GrassPatch { // shaders/grass.slang, assim como GrassConstants
    float x = 0;
    float z = 0;
    uint32_t seed = 0;
    uint32_t reserved = 0;
};
struct GrassConstants {
    rhi::GpuAddress frame = 0;
    rhi::GpuAddress terrain = 0;
    rhi::GpuAddress patches = 0;
    uint32_t color = 0;
    uint32_t tipColor = 0;
    float height = 0;
    float width = 0;
    float distance = 0;
    float sway = 0;
    uint32_t channel = 0;
    uint32_t blades = 0;
    uint32_t drawn = 0;
    uint32_t segments = 0;
};
static_assert(sizeof(GrassConstants) == 64);

template <class T>
void write(rhi::Transient memory, const T& value) { std::memcpy(memory.data, &value, sizeof(value)); }

template <class T>
rhi::GpuAddress upload(rhi::CommandList& commands, std::span<const T> data) {
    const rhi::Transient memory = commands.allocate(data.size_bytes());
    std::memcpy(memory.data, data.data(), data.size_bytes());
    return memory.address;
}

ImageData normalImage(const TerrainData& data, const GridRect& area) {
    ImageData image{{area.width(), area.depth()}, std::vector<std::byte>(area.count() * 4)};
    size_t at = 0;
    const auto pack = [](float v) { return static_cast<std::byte>(std::lround((v * 0.5f + 0.5f) * 255)); };
    for (uint32_t z = area.z0; z < area.z1; ++z)
        for (uint32_t x = area.x0; x < area.x1; ++x, at += 4) {
            const Vec3 normal = data.normal(x, z);
            image.rgba[at] = pack(normal.x);
            image.rgba[at + 1] = pack(normal.z);
        }
    return image;
}

ImageData groundImage(const TerrainData& data, const GridRect& area) {
    ImageData image{{area.width(), area.depth()}, std::vector<std::byte>(area.count() * 4)};
    for (uint32_t z = area.z0; z < area.z1; ++z)
        std::memcpy(image.rgba.data() + size_t{z - area.z0} * area.width() * 4,
                    data.ground().data() + size_t{z} * data.points() + area.x0, size_t{area.width()} * 4);
    return image;
}

Vec4 sphereOf(const TerrainData& data, Vec3 origin, uint32_t x, uint32_t z, uint32_t squares, HeightRange range) {
    const float half = static_cast<float>(squares) * data.cell() * 0.5f;
    const float edge = data.width() * 0.5f;
    const Vec3 center{static_cast<float>(x) * data.cell() - edge + half, (range.low + range.high) * 0.5f,
                      static_cast<float>(z) * data.cell() - edge + half};
    return toVec4(origin + center, length({half, (range.high - range.low) * 0.5f, half}));
}

} // namespace

TerrainPass::TerrainPass(rhi::Device& device, std::filesystem::path shaderDir)
    : device_(device), shaderDir_(std::move(shaderDir)) {
    std::vector<uint32_t> indices;
    indices.reserve(kIndexCount);
    for (uint32_t z = 0; z < kPatch; ++z)
        for (uint32_t x = 0; x < kPatch; ++x) {
            const uint32_t a = z * (kPatch + 1) + x, b = a + kPatch + 1; // a divisão de TerrainData
            indices.insert(indices.end(), {a, b, b + 1, a, b + 1, a + 1});
        }
    indices_ = device.createBuffer(std::as_bytes(std::span(indices)));
}

TerrainPass::~TerrainPass() {
    for (const auto& [data, copy] : copies_) release(copy);
    for (const rhi::PipelineHandle pipeline : {color_, dull_, grass_, depth_[0], depth_[1], depth_[2], depth_[3], capture_}) device_.destroy(pipeline);
    device_.destroy(indices_);
}

void TerrainPass::release(const Copy& copy) {
    device_.destroy(copy.heights);
    device_.destroy(copy.plants);
    device_.destroy(copy.normals);
    device_.destroy(copy.ground);
}

void TerrainPass::reset(uint32_t samples) {
    for (const rhi::PipelineHandle pipeline : {color_, dull_, grass_, depth_[0], depth_[1], depth_[2], depth_[3], capture_}) device_.destroy(pipeline);
    const auto ground = readFile(shaderDir_ / "terrain.spv");
    const auto grass = readFile(shaderDir_ / "grass.spv");
    color_ = device_.createPipeline({.shader = ground, .format = rhi::Format::Hdr, .samples = samples});
    dull_ = device_.createPipeline({.shader = ground, .fragmentEntry = "dullMain", .format = rhi::Format::Hdr, .samples = samples});
    grass_ = device_.createPipeline({.shader = grass, .format = rhi::Format::Hdr, .samples = samples, .cullBack = false});
    capture_ = device_.createPipeline({.shader = ground, .vertexEntry = "captureVertex", .fragmentEntry = "captureFragment",
                                       .format = rhi::Format::Hdr, .cullBack = false});
    const auto depth = [&](Depth kind, bool clamp, float slope, uint32_t samplesPerPixel = 1, float bias = 0) {
        depth_[static_cast<size_t>(kind)] = device_.createPipeline({.shader = ground, .vertexEntry = "depthMain", .fragmentEntry = nullptr,
                                                                    .samples = samplesPerPixel, .depthClamp = clamp, .depthBias = bias,
                                                                    .depthBiasSlope = slope});
    };
    depth(Depth::Camera, false, 0);
    depth(Depth::Sun, true, -1.5f);
    depth(Depth::Lamp, false, -1.5f);
    depth(Depth::First, false, -0.5f, samples, -8);
}

void TerrainPass::createTextures(const TerrainData& data, Copy& copy, bool mipmaps) {
    device_.destroy(copy.normals);
    device_.destroy(copy.ground);
    copy.normals = copy.ground = {};
    copy.normals = device_.createTexture(normalImage(data, data.whole()), {.mipmaps = mipmaps, .srgb = false});
    copy.ground = device_.createTexture(groundImage(data, data.whole()), {.mipmaps = mipmaps, .srgb = false});
    copy.edited = !mipmaps;
}

void TerrainPass::update(rhi::CommandList& commands, const TerrainData& data, Copy& copy) {
    const std::optional<GridRect> changed = data.changedSince(copy.revision);
    copy.revision = data.revision();
    if (!changed || !copy.heights) {
        release(copy);
        copy.heights = copy.plants = {};
        copy.normals = copy.ground = {};
        copy.heights = device_.createBuffer(std::as_bytes(data.heights()));
        copy.plants = device_.createBuffer(std::as_bytes(data.plants()));
        createTextures(data, copy, true);
        return;
    }
    if (changed->empty()) return;
    const size_t first = size_t{changed->z0} * data.points(), count = size_t{changed->depth()} * data.points();
    commands.updateBuffer(copy.heights, first * 4, std::as_bytes(data.heights().subspan(first, count)));
    commands.updateBuffer(copy.plants, first * 4, std::as_bytes(data.plants().subspan(first, count)));
    if (!copy.edited) return createTextures(data, copy, false); // começou a ser editado
    // A normal depende dos vizinhos.
    const GridRect around{changed->x0 > 0 ? changed->x0 - 1 : 0, changed->z0 > 0 ? changed->z0 - 1 : 0,
                          std::min(changed->x1 + 1, data.points()), std::min(changed->z1 + 1, data.points())};
    commands.updateTexture(copy.normals, around.x0, around.z0, normalImage(data, around));
    commands.updateTexture(copy.ground, changed->x0, changed->z0, groundImage(data, *changed));
}

void TerrainPass::prepare(rhi::CommandList& commands, std::span<const TerrainBatch> batches, Vec3 eye, float detail) {
    grounds_.clear();
    patches_.clear();
    spheres_.clear();
    std::erase_if(copies_, [&](auto& entry) {
        if (++entry.second.idle < kIdleFrames) return false;
        release(entry.second);
        return true;
    });
    for (const TerrainBatch& batch : batches) {
        if (!batch.data) throw std::invalid_argument("terreno sem dados");
        const TerrainData& data = *batch.data;
        Copy& copy = copies_[&data];
        copy.idle = 0;
        update(commands, data, copy);

        const float reach = detail * data.cell();
        selectPatches(data, eye - batch.origin, reach, chosen_);
        const size_t first = patches_.size();
        for (const TerrainPatch& patch : chosen_) {
            patches_.push_back({patch.x, patch.z, patch.level, 0});
            spheres_.push_back(sphereOf(data, batch.origin, patch.x, patch.z, kPatch << patch.level, patch.range));
        }
        TerrainInfo info{.origin = batch.origin,
                         .cell = data.cell(),
                         .heights = device_.address(copy.heights),
                         .plants = device_.address(copy.plants),
                         .side = data.side(),
                         .detail = std::max(reach, 96 * data.cell()), // o mesmo limite de selectPatches()
                         .normals = copy.normals.id,
                         .ground = copy.ground.id,
                         .tile = std::max(batch.tile, 0.01f),
                         .roughness = std::clamp(batch.roughness, 0.0f, 1.0f),
                         .cliff = batch.cliff > TerrainData::kChannels ? 0 : batch.cliff,
                         .cliffAngle = batch.cliffAngle,
                         .layers = {}};
        for (size_t i = 0; i < batch.layers.size(); ++i)
            info.layers[i] = {batch.layers[i].color.packed(), batch.layers[i].texture, batch.layers[i].normalMap, 0};
        const rhi::Transient memory = commands.allocate(sizeof(info));
        write(memory, info);
        grounds_.push_back({&batch, memory.address, first, patches_.size() - first});
    }
}

void TerrainPass::push(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress info, rhi::GpuAddress patches,
                       uint32_t matrix, rhi::GpuAddress captures) const {
    const PatchConstants constants{frame, info, patches, matrix, 0, captures};
    commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
}

uint32_t TerrainPass::drawPatches(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, uint32_t matrix, bool shaded) {
    uint32_t total = 0;
    commands.setIndexBuffer(indices_);
    for (const Ground& ground : grounds_) {
        visible_.resize(ground.count);
        const uint32_t count = cull(std::span(spheres_).subspan(ground.first, ground.count), planes, visible_.data());
        if (count == 0) continue;
        const rhi::Transient memory = commands.allocate(count * sizeof(GpuPatch));
        for (uint32_t i = 0; i < count; ++i) static_cast<GpuPatch*>(memory.data)[i] = patches_[ground.first + visible_[i]];
        if (shaded) commands.setPipeline(ground.batch->roughness < SurroundingsPass::kSmooth ? color_ : dull_);
        push(commands, frame, ground.info, memory.address, matrix);
        commands.drawIndexed(kIndexCount, count);
        total += count;
    }
    return total;
}

uint32_t TerrainPass::drawDepth(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, Depth kind, uint32_t matrix) {
    if (empty()) return 0;
    commands.setPipeline(depth_[static_cast<size_t>(kind)]);
    return drawPatches(commands, frame, planes, matrix);
}

uint32_t TerrainPass::draw(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes) {
    if (empty()) return 0;
    return drawPatches(commands, frame, planes, 0, true);
}

void TerrainPass::drawGrass(rhi::CommandList& commands, rhi::GpuAddress frame, const CullPlanes& planes, Vec3 eye, float amount) {
    if (!(amount > 0)) return;
    bool ready = false;
    std::vector<GrassPatch> close, far;
    for (const Ground& ground : grounds_) {
        const TerrainData& data = *ground.batch->data;
        const Vec3 from = eye - ground.batch->origin;
        const float half = data.width() * 0.5f;
        for (const GrassLook& look : ground.batch->grass) {
            const auto blades = static_cast<uint32_t>(std::clamp(look.density * kGrassPatch * kGrassPatch * amount, 0.0f, static_cast<float>(kMaxBlades)));
            const float distance = std::min(look.distance, 500.0f) * (0.5f + 0.5f * amount);
            if (blades == 0 || !(distance > 0) || !(look.height > 0) || look.channel >= TerrainData::kChannels) continue;
            close.clear();
            far.clear();
            const auto index = [&](float v) { return static_cast<int>(std::floor((std::clamp(v, -half, half) + half) / kGrassPatch)); };
            for (int pz = index(from.z - distance); pz <= index(from.z + distance); ++pz)
                for (int px = index(from.x - distance); px <= index(from.x + distance); ++px) {
                    const float x = static_cast<float>(px) * kGrassPatch - half, z = static_cast<float>(pz) * kGrassPatch - half;
                    const auto gap = [](float v, float low) { return std::max({low - v, v - low - kGrassPatch, 0.0f}); };
                    if (std::hypot(gap(from.x, x), gap(from.z, z)) >= distance) continue;
                    const auto point = [&](float v) { return std::clamp((v + half) / data.cell(), 0.0f, static_cast<float>(data.side())); };
                    const auto x0 = static_cast<uint32_t>(point(x)), x1 = static_cast<uint32_t>(std::ceil(point(x + kGrassPatch)));
                    const auto z0 = static_cast<uint32_t>(point(z)), z1 = static_cast<uint32_t>(std::ceil(point(z + kGrassPatch)));
                    bool any = false;
                    HeightRange range{data.height(x0, z0), data.height(x0, z0)};
                    for (uint32_t gz = z0; gz <= z1; ++gz)
                        for (uint32_t gx = x0; gx <= x1; ++gx) {
                            any |= data.plants(gx, gz)[look.channel] > 0;
                            range = {std::min(range.low, data.height(gx, gz)), std::max(range.high, data.height(gx, gz))};
                        }
                    if (!any) continue;
                    range.high += look.height * 1.5f;
                    constexpr float kHalf = kGrassPatch * 0.5f;
                    const Vec3 center{x + kHalf, (range.low + range.high) * 0.5f, z + kHalf};
                    const float tall = (range.high - range.low) * 0.5f;
                    const Vec4 sphere = toVec4(ground.batch->origin + center, length({kHalf, tall, kHalf}) + look.height);
                    uint32_t found = 0;
                    if (cull(std::span(&sphere, 1), planes, &found) == 0) continue;
                    const float nearest = std::hypot(gap(from.x, x), gap(from.z, z), std::max({range.low - from.y, from.y - range.high, 0.0f}));
                    if (nearest >= distance) continue;
                    (nearest < distance * 0.5f ? close : far)
                        .push_back({x, z, static_cast<uint32_t>(px) * 0x9E3779B9u ^ static_cast<uint32_t>(pz) * 0x85EBCA6Bu, 0});
                }
            // Na metade mais distante, o shader mostra só metade das folhas, com um pouco de folga.
            for (const bool detailed : {true, false}) {
                const std::vector<GrassPatch>& list = detailed ? close : far;
                if (list.empty()) continue;
                if (!std::exchange(ready, true)) commands.setPipeline(grass_);
                const uint32_t segments = detailed ? 3 : 2;
                const uint32_t drawn = detailed ? blades : blades - blades * 11 / 25;
                const GrassConstants constants{.frame = frame,
                                               .terrain = ground.info,
                                               .patches = upload(commands, std::span<const GrassPatch>(list)),
                                               .color = look.color.packed(),
                                               .tipColor = look.tipColor.packed(),
                                               .height = look.height,
                                               .width = look.width,
                                               .distance = distance,
                                               .sway = look.sway,
                                               .channel = look.channel,
                                               .blades = blades,
                                               .drawn = drawn,
                                               .segments = segments};
                commands.pushConstants(std::as_bytes(std::span(&constants, 1)));
                commands.draw(static_cast<uint32_t>(list.size()) * drawn * (segments * 2 - 1) * 3);
            }
        }
    }
}

void TerrainPass::gather(Vec3 lamp, float range) {
    near_.clear();
    nearSpheres_.clear();
    if (range < 0) return;
    for (uint32_t i = 0; i < grounds_.size(); ++i) {
        const TerrainBatch& batch = *grounds_[i].batch;
        const TerrainData& data = *batch.data;
        const Vec3 at = lamp - batch.origin;
        const float half = data.width() * 0.5f, size = static_cast<float>(kPatch) * data.cell();
        if (std::abs(at.x) > half + range || std::abs(at.z) > half + range) continue;
        const auto block = [&](float v) { return static_cast<uint32_t>(std::clamp((v + half) / size, 0.0f, static_cast<float>(data.side() / kPatch - 1))); };
        for (uint32_t z = block(at.z - range); z <= block(at.z + range); ++z)
            for (uint32_t x = block(at.x - range); x <= block(at.x + range); ++x) {
                const HeightRange heights = data.range(0, x, z);
                if (heights.low > at.y + range || heights.high < at.y - range) continue;
                near_.push_back({i, {x * kPatch, z * kPatch, 0, 1}});
                nearSpheres_.push_back(sphereOf(data, batch.origin, x * kPatch, z * kPatch, kPatch, heights));
            }
    }
}

uint32_t TerrainPass::aim(const CullPlanes& planes, uint64_t& contents) {
    visible_.resize(near_.size());
    aimed_ = cull(nearSpheres_, planes, visible_.data());
    for (uint32_t i = 0; i < aimed_; ++i) {
        const Near& found = near_[visible_[i]];
        const TerrainBatch& batch = *grounds_[found.ground].batch;
        const std::array what{batch.data->revision(), uint64_t{found.patch.x} << 32 | found.patch.z};
        contents = mix(contents, std::as_bytes(std::span(what)));
        contents = mix(contents, std::as_bytes(std::span(&batch.origin, 1)));
    }
    return aimed_;
}

void TerrainPass::drawAimed(rhi::CommandList& commands, rhi::GpuAddress frame, uint32_t matrix) {
    if (aimed_ == 0) return;
    commands.setPipeline(depth_[static_cast<size_t>(Depth::Lamp)]);
    commands.setIndexBuffer(indices_);
    const rhi::Transient memory = commands.allocate(aimed_ * sizeof(GpuPatch));
    for (uint32_t i = 0; i < aimed_; ++i) static_cast<GpuPatch*>(memory.data)[i] = near_[visible_[i]].patch;
    for (uint32_t first = 0; first < aimed_;) { // em ordem de terreno
        const uint32_t ground = near_[visible_[first]].ground;
        uint32_t end = first + 1;
        while (end < aimed_ && near_[visible_[end]].ground == ground) ++end;
        push(commands, frame, grounds_[ground].info, memory.address + first * sizeof(GpuPatch), matrix);
        commands.drawIndexed(kIndexCount, end - first);
        first = end;
    }
}

uint32_t TerrainPass::collect(Vec3 eye, uint32_t firstView, float detail) {
    const size_t before = collected_.size();
    for (uint32_t i = 0; i < grounds_.size(); ++i) {
        const TerrainBatch& batch = *grounds_[i].batch;
        const TerrainData& data = *batch.data;
        const auto split = [&](const auto& self, uint32_t level, uint32_t x, uint32_t z) -> void {
            const uint32_t squares = kPatch << level;
            const Vec4 sphere = sphereOf(data, batch.origin, x * squares, z * squares, squares, data.range(level, x, z));
            const Vec3 offset = Vec3{sphere.x, sphere.y, sphere.z} - eye;
            if (level > 0 && length(offset) < sphere.w * detail) {
                for (uint32_t child = 0; child < 4; ++child) self(self, level - 1, x * 2 + (child & 1), z * 2 + (child >> 1));
                return;
            }
            const uint32_t faces = facesTouched(offset, sphere.w);
            for (uint32_t face = 0; face < 6; ++face)
                if (faces >> face & 1) collected_.push_back({i, {x * squares, z * squares, level, 1 | (firstView + face) << 1}});
        };
        const uint32_t top = data.levels() - 1, blocks = data.side() / kPatch >> top;
        for (uint32_t z = 0; z < blocks; ++z)
            for (uint32_t x = 0; x < blocks; ++x) split(split, top, x, z);
    }
    return static_cast<uint32_t>(collected_.size() - before) * kIndexCount / 3;
}

void TerrainPass::drawCollected(rhi::CommandList& commands, rhi::GpuAddress frame, rhi::GpuAddress captures) {
    if (collected_.empty()) return;
    std::ranges::stable_sort(collected_, {}, &Near::ground);
    commands.setPipeline(capture_);
    commands.setIndexBuffer(indices_);
    const rhi::Transient memory = commands.allocate(collected_.size() * sizeof(GpuPatch));
    for (size_t i = 0; i < collected_.size(); ++i) static_cast<GpuPatch*>(memory.data)[i] = collected_[i].patch;
    for (size_t first = 0; first < collected_.size();) {
        const uint32_t ground = collected_[first].ground;
        size_t end = first + 1;
        while (end < collected_.size() && collected_[end].ground == ground) ++end;
        push(commands, frame, grounds_[ground].info, memory.address + first * sizeof(GpuPatch), 0, captures);
        commands.drawIndexed(kIndexCount, static_cast<uint32_t>(end - first));
        first = end;
    }
}

} // namespace eng
