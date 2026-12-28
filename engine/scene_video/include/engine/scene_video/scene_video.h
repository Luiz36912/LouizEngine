#pragma once
#include <engine/audio/audio.h>
#include <engine/core/math.h>
#include <engine/ecs/world.h>
#include <engine/rhi/device.h>
#include <engine/video_player/video_player.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eng {

// Toca os componentes Video que estiverem ao alcance. Cada um começa quando a pessoa se aproxima.
class SceneVideo {
public:
    // device e audio devem viver mais que este objeto; audio pode ser nullptr.
    SceneVideo(rhi::Device& device, Audio* audio, std::filesystem::path assetDir)
        : device_(device), audio_(audio), assetDir_(std::move(assetDir)) {}

    // Uma vez por quadro. listener: onde está quem vê e ouve.
    void update(World& world, Vec3 listener, double seconds);
    void upload(rhi::CommandList& commands); // depois de update(), antes de desenhar

    struct Shown {
        Entity entity;
        const VideoPlayer* player = nullptr;
    };
    const std::vector<Shown>& shown() const { return shown_; } // até o próximo update()

private:
    struct Playing {
        uint32_t generation = 0;
        bool loop = false;
        std::unique_ptr<VideoPlayer> player;
        uint32_t seen = 0;
    };

    rhi::Device& device_;
    Audio* audio_;
    std::filesystem::path assetDir_;
    std::unordered_map<uint32_t, Playing> playing_; // por Entity::index
    std::vector<Shown> shown_;
    uint32_t stamp_ = 0;
};

} // namespace eng
