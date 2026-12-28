#include "check.h"

#include <engine/audio/audio.h>

#include <engine/core/file.h>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace eng;

namespace {

const StringId kHum("sounds/hum.wav");
const StringId kHit("sounds/hit.wav");

struct Level {
    float left = 0;
    float right = 0;
};

// Sem placa de som: mede a mistura que iria para ela.
Level listen(Audio& audio, float seconds) {
    std::vector<float> samples(static_cast<size_t>(seconds * 48000) * 2);
    audio.render(samples);
    Level level;
    for (size_t i = 0; i < samples.size(); i += 2) {
        level.left += samples[i] * samples[i];
        level.right += samples[i + 1] * samples[i + 1];
    }
    const float count = static_cast<float>(samples.size()) / 2;
    return {std::sqrt(level.left / count), std::sqrt(level.right / count)};
}

Audio open() { return Audio(DEMO_ASSETS, Audio::Output::Manual); }

void effects() {
    Audio audio = open();
    CHECK(listen(audio, 0.1f).left == 0);
    const VoiceId hit = audio.play(kHit);
    CHECK(hit != 0 && audio.playing(hit));
    CHECK(listen(audio, 0.05f).left > 0.05f);
    listen(audio, 0.5f);
    CHECK(!audio.playing(hit)); // terminou sozinho
    audio.update();

    const VoiceId loop = audio.play(kHum, {.loop = true});
    listen(audio, 3); // o arquivo tem 2 s
    CHECK(audio.playing(loop) && listen(audio, 0.2f).left > 0.05f);
    audio.setVolume(VolumeGroup::Effects, 0);
    listen(audio, 0.1f);
    CHECK(listen(audio, 0.1f).left < 0.001f);
    audio.setVolume(VolumeGroup::Effects, 1);
    audio.pause(loop, true);
    listen(audio, 0.1f);
    audio.update();
    CHECK(audio.playing(loop) && listen(audio, 0.1f).left < 0.001f); // parado, mas ainda ali
    audio.pause(loop, false);
    CHECK(listen(audio, 0.2f).left > 0.05f);
    audio.stop(loop);
    audio.stop(loop); // número antigo não tem efeito
    listen(audio, 0.1f);
    CHECK(listen(audio, 0.1f).left < 0.001f);
}

void space() {
    Audio audio = open();
    audio.setListener({0, 0, 0}, {0, 0, -1});
    const VoiceId voice = audio.play(kHum, {.loop = true, .position = Vec3{5, 0, 0}, .distance = 40});
    listen(audio, 0.2f);
    const Level right = listen(audio, 0.5f);
    CHECK(right.right > right.left * 1.5f);
    audio.move(voice, {-5, 0, 0});
    listen(audio, 0.2f);
    const Level left = listen(audio, 0.5f);
    CHECK(left.left > left.right * 1.5f);
    audio.move(voice, {-30, 0, 0});
    listen(audio, 0.2f);
    CHECK(listen(audio, 0.5f).left < left.left * 0.6f);
    audio.move(voice, {-50, 0, 0});
    listen(audio, 0.2f);
    CHECK(listen(audio, 0.5f).left < 0.001f);
    CHECK(audio.play(kHit, {.position = Vec3{100, 0, 0}}) == 0); // longe demais: nem começa
}

void music() {
    Audio audio = open();
    const VoiceId tune = audio.play(kHum, {.group = VolumeGroup::Music});
    audio.setVolume(VolumeGroup::Effects, 0);
    CHECK(listen(audio, 0.5f).left > 0.05f);
    audio.setVolume(VolumeGroup::Music, 0);
    listen(audio, 0.1f);
    CHECK(listen(audio, 0.5f).left < 0.001f);
    audio.setVolume(VolumeGroup::Music, 1);
    listen(audio, 2);
    CHECK(!audio.playing(tune)); // uma vez só
    const VoiceId speech = audio.play(kHum, {.group = VolumeGroup::Voices});
    CHECK(listen(audio, 0.5f).left > 0.05f);
    audio.setVolume(VolumeGroup::Voices, 0);
    listen(audio, 0.1f);
    CHECK(listen(audio, 0.5f).left < 0.001f && audio.playing(speech));
    audio.setVolume(VolumeGroup::Voices, 1);
    audio.stop(speech);
    audio.setVolume(VolumeGroup::Effects, 1);
    audio.playMusic(StringId("sounds/music.wav"));
    listen(audio, 1);
    CHECK(listen(audio, 1).left > 0.01f);
    listen(audio, 16); // dá a volta
    CHECK(listen(audio, 1).left > 0.01f);
    audio.playMusic({});
    listen(audio, 1.5f);
    audio.update();
    CHECK(listen(audio, 0.5f).left < 0.001f);
}

// Um arquivo que já está na memória, como a trilha de um vídeo.
void memory() {
    Audio audio = open();
    std::vector<std::byte> file = readFile(std::filesystem::path(DEMO_ASSETS) / "sounds" / "hum.wav");
    const VoiceId voice = audio.play(std::move(file));
    CHECK(voice != 0 && audio.playing(voice));
    CHECK(listen(audio, 0.5f).left > 0.05f);
    const std::optional<double> time = audio.time(voice);
    CHECK(time && *time > 0.4 && *time < 0.6);
    listen(audio, 2);
    CHECK(!audio.playing(voice) && !audio.time(voice));
    audio.update();
    CHECK(throws<std::runtime_error>([&] { audio.play(std::vector<std::byte>(100)); }));
    CHECK(throws<std::runtime_error>([&] { audio.play(std::vector<std::byte>()); }));
    CHECK(!audio.time(0));
}

void limits() {
    Audio audio = open();
    CHECK(audio.play(StringId("sounds/nada.wav")) == 0);
    CHECK(audio.play(StringId("textures/crate.png")) == 0);
    CHECK(audio.play(StringId("../../game.json")) == 0);
    const VoiceId loop = audio.play(kHum, {.loop = true});
    VoiceId last = 0;
    for (int i = 0; i < 300; ++i) last = audio.play(kHit);
    CHECK(audio.playing(loop) && audio.playing(last)); // os antigos cederam lugar, o contínuo não
    listen(audio, 0.1f);
}

} // namespace

int main() {
    effects();
    space();
    music();
    memory();
    limits();
    return testResult();
}
