#include "asset_loader.h"

#include "spread_edges.h"

#include <engine/core/file.h>
#include <engine/platform/image.h>
#include <engine/textures/pack.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <span>
#include <utility>

namespace eng {
namespace {

constexpr size_t kLarge = size_t{2048} * 1024; // pontos; menores pouco pesam, e a compressão tira um pouco da qualidade

void grow(Bounds& bounds, Vec3 p) {
    bounds.low = {std::min(bounds.low.x, p.x), std::min(bounds.low.y, p.y), std::min(bounds.low.z, p.z)};
    bounds.high = {std::max(bounds.high.x, p.x), std::max(bounds.high.y, p.y), std::max(bounds.high.z, p.z)};
}

using Boxes = std::vector<std::optional<Bounds>>; // dos vértices que seguem cada osso, no espaço da malha

void growBoxes(Boxes& boxes, std::span<const Vertex> vertices, std::span<const SkinVertex> skin) {
    for (size_t i = 0; i < skin.size(); ++i) {
        for (size_t k = 0; k < 4; ++k) {
            if (skin[i].weights[k] == 0) continue;
            std::optional<Bounds>& box = boxes[skin[i].bones[k]];
            const Vec3 p = vertices[i].position;
            if (box) grow(*box, p);
            else box = Bounds{p, p};
        }
    }
}

// Para medir até onde chega uma pose que não está no arquivo.
void measureParts(const ModelData& model, LoadedFile& file) {
    Boxes boxes(model.rig->bones.size());
    file.shapeReach.assign(model.rig->shapes.size(), 0);
    for (const ModelPart& part : model.parts) {
        growBoxes(boxes, part.mesh.vertices, part.skin);
        for (size_t i = 0; i < part.shapes.size(); ++i) {
            float& reach = file.shapeReach[part.shapeSlots[i % part.shapeSlots.size()]];
            reach = std::max(reach, length(part.shapes[i].position));
        }
    }
    for (const std::optional<Bounds>& box : boxes)
        file.spheres.push_back(box ? toVec4((box->low + box->high) * 0.5f, length(box->high - box->low) * 0.5f) : Vec4{0, 0, 0, -1});
}

// O mais longe da origem que a parte chega em qualquer momento das animações.
Vec3 reachOf(const Rig& rig, const ModelPart& part) {
    constexpr int kSamples = 16; // por animação
    constexpr float kSlack = 1.1f; // entre uma amostra e outra, e em misturas
    Boxes boxes(rig.bones.size());
    growBoxes(boxes, shapedMesh(rig, part).vertices, part.skin);
    Vec3 reach;
    Pose pose;
    std::vector<Mat3x4> nodes(rig.nodes.size());
    std::vector<Mat3x4> bones(rig.bones.size());
    const auto measure = [&] {
        placeNodes(rig, pose, nodes);
        placeBones(rig, nodes, bones);
        for (size_t bone = 0; bone < boxes.size(); ++bone) {
            if (!boxes[bone]) continue;
            for (int corner = 0; corner < 8; ++corner) {
                const auto& [low, high] = *boxes[bone];
                const Vec3 p = transformPoint(bones[bone], {corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y,
                                                            corner & 4 ? high.z : low.z});
                reach = {std::max(reach.x, std::abs(p.x)), std::max(reach.y, std::abs(p.y)), std::max(reach.z, std::abs(p.z))};
            }
        }
    };
    restPose(rig, pose);
    measure();
    for (const Clip& clip : rig.clips) {
        for (int i = 0; i < kSamples; ++i) {
            sampleClip(rig, clip, clip.seconds * static_cast<float>(i) / (kSamples - 1), pose);
            measure();
        }
    }
    // Caído, o corpo se deita para qualquer lado.
    const float widest = std::max({reach.x, reach.y, reach.z}) * 0.75f;
    return Vec3{std::max(reach.x, widest), std::max(reach.y, widest), std::max(reach.z, widest)} * kSlack;
}

} // namespace

size_t LoadedFile::bytes() const {
    size_t total = image.rgba.size();
    for (const std::optional<ImageData>& one : images) total += one ? one->rgba.size() : 0;
    for (const std::optional<PackedImage>& one : packed) total += one ? one->blocks.size() : 0;
    for (const ModelPart& part : model.parts)
        total += std::span(part.mesh.vertices).size_bytes() + std::span(part.mesh.indices).size_bytes() + std::span(part.skin).size_bytes() +
                 std::span(part.shapes).size_bytes();
    return total;
}

AssetLoader::~AssetLoader() {
    {
        const std::scoped_lock lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (std::thread& thread : threads_) thread.join();
}

void AssetLoader::request(const Job& job) {
    {
        const std::scoped_lock lock(mutex_);
        jobs_.push_back(job);
    }
    if (threads_.empty()) {
        const uint32_t readers = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 3u);
        for (uint32_t i = 0; i < readers; ++i) threads_.emplace_back([this] { run(); });
    }
    wake_.notify_one();
}

std::optional<std::pair<AssetLoader::Job, LoadedFile>> AssetLoader::take() {
    const std::scoped_lock lock(mutex_);
    if (ready_.empty()) return std::nullopt;
    auto result = std::move(ready_.front());
    ready_.pop_front();
    return result;
}

LoadedFile AssetLoader::now(const Job& job) {
    {
        std::unique_lock lock(mutex_);
        finished_.wait(lock, [&] { return std::ranges::find(reading_, job) == reading_.end(); });
        const auto ready = std::ranges::find(ready_, job, &std::pair<Job, LoadedFile>::first);
        if (ready != ready_.end()) {
            LoadedFile file = std::move(ready->second);
            ready_.erase(ready);
            return file;
        }
        std::erase(jobs_, job);
    }
    return read(job);
}

// As de relevo ficam de fora: são números exatos, não cores.
void AssetLoader::packLarge(LoadedFile& file) const {
    file.packed.resize(file.images.size());
    std::vector<bool> exact(file.images.size());
    for (const ModelPart& part : file.model.parts)
        for (const std::optional<size_t>& index : {part.normalMap, part.surfaceMap})
            if (index) exact[*index] = true;
    for (size_t i = 0; i < file.images.size(); ++i) {
        std::optional<ImageData>& image = file.images[i];
        if (!pack_ || !image || exact[i] || size_t{image->size.width} * image->size.height < kLarge) continue;
        file.packed[i] = packImage(*image);
        image.reset();
    }
}

LoadedFile AssetLoader::read(const Job& job) const {
    LoadedFile file;
    try {
        const std::vector<std::byte> bytes = readFile(resolveInside(folder_, job.asset.text()));
        if (job.kind != Kind::Model) {
            file.image = decodeImage(bytes); // PNG ou JPEG
            if (job.kind == Kind::Color) spreadEdges(file.image);
            return file;
        }
        ModelData& model = file.model;
        model = loadGlb(bytes);
        file.images.resize(model.images.size());
        bool first = true;
        for (const ModelPart& part : model.parts) {
            for (const std::optional<size_t>& index : {part.image, part.normalMap, part.surfaceMap})
                if (index && !file.images[*index]) file.images[*index] = decodeImage(model.images[*index]);
            if (model.rig) file.reach.push_back(reachOf(*model.rig, part));
            for (const Vertex& vertex : restMesh(model, part).vertices) {
                if (first) file.bounds = {vertex.position, vertex.position};
                first = false;
                grow(file.bounds, vertex.position);
            }
        }
        packLarge(file);
        if (model.rig) {
            file.bones = restBones(*model.rig);
            measureParts(model, file);
            RigBoxes boxes(*model.rig);
            for (const ModelPart& part : model.parts) boxes.add(*model.rig, part.mesh.vertices, part.skin);
            file.ragdoll = planRagdoll(*model.rig, boxes);
        }
    } catch (const std::exception& error) {
        file = {};
        file.error = error.what();
    }
    return file;
}

void AssetLoader::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
        if (stop_) return;
        const Job job = jobs_.front();
        jobs_.pop_front();
        reading_.push_back(job);
        lock.unlock();
        LoadedFile file = read(job);
        lock.lock();
        ready_.emplace_back(job, std::move(file));
        reading_.erase(std::ranges::find(reading_, job));
        finished_.notify_all();
    }
}

} // namespace eng
