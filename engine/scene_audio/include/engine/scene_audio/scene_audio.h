#pragma once
#include <engine/audio/audio.h>
#include <engine/scene/scene.h>

#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace eng {

// Toca a música da cena e os componentes Sound que estiverem ao alcance.
class SceneAudio {
public:
    explicit SceneAudio(Audio& audio) : audio_(audio) {} // audio deve viver mais que este objeto

    // Uma vez por quadro, com a posição e a direção (unitária) de quem ouve.
    void update(World& world, const SceneSettings& settings, Vec3 position, Vec3 forward);

private:
    struct Playing {
        uint32_t generation = 0;
        StringId asset;
        VoiceId voice = 0;
        uint32_t seen = 0;
        float pitch = 1; // o de agora, que vai aos poucos até Sound::pitch
        bool paused = false;
    };

    Audio& audio_;
    std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
    std::unordered_map<uint32_t, Playing> playing_; // por Entity::index
    uint32_t stamp_ = 0;
};

} // namespace eng
