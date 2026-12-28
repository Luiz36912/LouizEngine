#include <engine/scene_audio/scene_audio.h>

#include <engine/scene/hierarchy.h>

#include <chrono>
#include <cmath>
#include <optional>
#include <utility>

namespace eng {

void SceneAudio::update(World& world, const SceneSettings& settings, Vec3 position, Vec3 forward) {
    audio_.setListener(position, forward);
    audio_.playMusic(settings.music, settings.musicVolume);

    constexpr float kPitchRate = 8; // por segundo
    const auto now = std::chrono::steady_clock::now();
    const float seconds = std::chrono::duration<float>(now - std::exchange(last_, now)).count();
    const float approach = 1 - std::exp(-kPitchRate * seconds);
    ++stamp_;
    world.each<const Sound, const Transform>([&](Entity entity, const Sound& sound, const Transform&) {
        const Vec3 place = worldTransform(world, entity).position;
        const bool everywhere = sound.music || sound.distance <= 0;
        if (!everywhere && length(place - position) >= sound.distance) return; // fora do alcance: para, logo abaixo
        Playing& current = playing_[entity.index];
        if (current.voice == 0 || current.generation != entity.generation || current.asset != sound.asset) {
            audio_.stop(current.voice);
            current = {entity.generation, sound.asset, 0, 0, sound.pitch};
            current.voice = audio_.play(sound.asset, {.volume = sound.volume,
                                                      .pitch = sound.pitch,
                                                      .loop = sound.loop,
                                                      .position = everywhere ? std::nullopt : std::optional(place),
                                                      .distance = sound.distance,
                                                      .group = sound.music   ? VolumeGroup::Music
                                                               : sound.voice ? VolumeGroup::Voices
                                                                             : VolumeGroup::Effects});
        }
        if (current.paused != sound.paused) audio_.pause(current.voice, current.paused = sound.paused);
        current.seen = stamp_;
        if (!everywhere) audio_.move(current.voice, place);
        audio_.setVolume(current.voice, sound.volume);
        if (current.pitch != sound.pitch) {
            const float left = sound.pitch - current.pitch;
            current.pitch = std::abs(left) < 0.002f ? sound.pitch : current.pitch + left * approach;
            audio_.setPitch(current.voice, current.pitch);
        }
    });
    std::erase_if(playing_, [&](const auto& entry) {
        if (entry.second.seen == stamp_) return false;
        audio_.stop(entry.second.voice);
        return true;
    });
    audio_.update();
}

} // namespace eng
