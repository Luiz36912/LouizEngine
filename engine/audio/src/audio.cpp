#include <engine/audio/audio.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <miniaudio.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr uint32_t kSampleRate = 48000;
constexpr size_t kMaxVoices = 64;
constexpr uint64_t kMusicFade = 800; // milissegundos

void check(ma_result result, const char* call) {
    if (result != MA_SUCCESS) throw std::runtime_error(std::format("{}: {}", call, ma_result_description(result)));
}

// Efeito decodificado inteiro na memória.
struct Clip {
    std::vector<float> samples;
    uint32_t channels = 0;
};

Clip decode(const std::vector<std::byte>& file) {
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, kSampleRate);
    ma_uint64 frames = 0;
    void* data = nullptr;
    check(ma_decode_memory(file.data(), file.size(), &config, &frames, &data), "decodificação");
    const std::unique_ptr<void, void (*)(void*)> owner(data, [](void* memory) { ma_free(memory, nullptr); });
    if (frames == 0) throw std::runtime_error("som vazio");
    Clip clip{std::vector<float>(static_cast<size_t>(frames) * config.channels), config.channels};
    std::memcpy(clip.samples.data(), data, clip.samples.size() * sizeof(float));
    return clip;
}

// De onde vem o som de uma voz. A miniaudio guarda ponteiros para ela: não pode mudar de lugar.
class Source {
public:
    Source() = default;
    virtual ~Source() = default;
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    virtual ma_data_source* handle() = 0;
};

class ClipSource final : public Source {
public:
    explicit ClipSource(const Clip& clip) {
        check(ma_audio_buffer_ref_init(ma_format_f32, clip.channels, clip.samples.data(), clip.samples.size() / clip.channels, &buffer_),
              "ma_audio_buffer_ref_init");
        buffer_.sampleRate = kSampleRate;
    }
    ~ClipSource() override { ma_audio_buffer_ref_uninit(&buffer_); }
    ma_data_source* handle() override { return &buffer_; }

private:
    ma_audio_buffer_ref buffer_{};
};

// Decodificado aos poucos enquanto toca.
class FileSource final : public Source {
public:
    explicit FileSource(std::vector<std::byte> file) : file_(std::move(file)) {
        const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, kSampleRate);
        check(ma_decoder_init_memory(file_.data(), file_.size(), &config, &decoder_), "decodificação");
    }
    ~FileSource() override { ma_decoder_uninit(&decoder_); }
    ma_data_source* handle() override { return &decoder_; }

private:
    std::vector<std::byte> file_;
    ma_decoder decoder_{};
};

// Um som tocando. Também não pode mudar de lugar.
struct Voice {
    std::unique_ptr<Source> source;
    ma_sound sound{};
    VoiceId id = 0;
    bool lasting = false; // não dá lugar a outro som

    Voice(ma_engine& engine, ma_sound_group& group, std::unique_ptr<Source> from, const SoundOptions& options, uint64_t fadeIn = 0)
        : source(std::move(from)) {
        const ma_uint32 flags = options.position ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION;
        check(ma_sound_init_from_data_source(&engine, source->handle(), flags, &group, &sound), "ma_sound_init");
        ma_sound_set_volume(&sound, options.volume);
        ma_sound_set_pitch(&sound, options.pitch);
        ma_sound_set_looping(&sound, options.loop ? MA_TRUE : MA_FALSE);
        if (options.position) {
            ma_sound_set_position(&sound, options.position->x, options.position->y, options.position->z);
            ma_sound_set_attenuation_model(&sound, ma_attenuation_model_linear);
            ma_sound_set_min_distance(&sound, options.distance * 0.1f);
            ma_sound_set_max_distance(&sound, options.distance);
        }
        if (fadeIn > 0) ma_sound_set_fade_in_milliseconds(&sound, 0, 1, fadeIn);
        ma_sound_start(&sound);
    }
    ~Voice() { ma_sound_uninit(&sound); }
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;
};

struct Engine {
    ma_engine handle{};

    explicit Engine(bool device) {
        ma_engine_config config = ma_engine_config_init();
        config.channels = 2;
        config.sampleRate = kSampleRate;
        config.noDevice = device ? MA_FALSE : MA_TRUE;
        check(ma_engine_init(&config, &handle), "ma_engine_init");
    }
    ~Engine() { ma_engine_uninit(&handle); }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
};

std::unique_ptr<Engine> openEngine(Audio::Output output) {
    if (output == Audio::Output::Device) {
        try {
            return std::make_unique<Engine>(true);
        } catch (const std::runtime_error& error) {
            log::warn("Sem saída de som: {}", error.what());
        }
    }
    return std::make_unique<Engine>(false);
}

struct Group {
    ma_sound_group handle{};

    explicit Group(ma_engine& engine) {
        check(ma_sound_group_init(&engine, 0, nullptr, &handle), "ma_sound_group_init");
    }
    ~Group() { ma_sound_group_uninit(&handle); }
    Group(const Group&) = delete;
    Group& operator=(const Group&) = delete;
};

} // namespace

struct Audio::Impl {
    std::filesystem::path assetDir;
    std::unique_ptr<Engine> engine; // cada membro é destruído antes daquilo de que depende
    Group effects{engine->handle};
    Group music{engine->handle};
    Group speech{engine->handle};
    std::map<uint32_t, std::optional<Clip>> clips; // por StringId::value(); vazio = com problema
    std::vector<std::unique_ptr<Voice>> voices;    // da mais antiga para a mais nova
    std::unique_ptr<Voice> track;
    std::unique_ptr<Voice> fading; // música anterior, sumindo
    StringId trackAsset;
    VoiceId nextVoice = 1;
    Vec3 listener;

    bool silent; // nada consome as amostras: o tempo dos sons não anda

    Impl(std::filesystem::path dir, Output output)
        : assetDir(std::move(dir)), engine(openEngine(output)), silent(output == Output::Device && !ma_engine_get_device(&engine->handle)) {}

    const Clip* clip(StringId asset) {
        const auto [entry, inserted] = clips.try_emplace(asset.value());
        if (inserted) {
            try {
                entry->second = decode(readFile(resolveInside(assetDir, asset.text())));
            } catch (const std::exception& error) {
                log::error("Som \"{}\": {}", asset.text(), error.what());
            }
        }
        return entry->second ? &*entry->second : nullptr;
    }

    // Abre lugar para mais uma voz; false se todas forem duradouras.
    bool makeRoom() {
        if (voices.size() < kMaxVoices) return true;
        std::erase_if(voices, [](const auto& voice) { return ma_sound_at_end(&voice->sound) == MA_TRUE; });
        if (voices.size() < kMaxVoices) return true;
        const auto oldest = std::ranges::find(voices, false, [](const auto& voice) { return voice->lasting; });
        if (oldest == voices.end()) return false;
        voices.erase(oldest);
        return true;
    }
    ma_sound_group& groupOf(VolumeGroup group) {
        return group == VolumeGroup::Music ? music.handle : group == VolumeGroup::Voices ? speech.handle : effects.handle;
    }
    VoiceId start(std::unique_ptr<Source> source, const SoundOptions& options, bool lasting) {
        auto voice = std::make_unique<Voice>(engine->handle, groupOf(options.group), std::move(source), options);
        voice->id = nextVoice++;
        voice->lasting = lasting;
        if (nextVoice == 0) nextVoice = 1;
        return voices.emplace_back(std::move(voice))->id;
    }

    // Faixas longas: decodificadas aos poucos, sem ficar na memória.
    VoiceId stream(StringId asset, const SoundOptions& options) {
        if (const auto known = clips.find(asset.value()); known != clips.end() && !known->second) return 0; // já deu problema
        if (!makeRoom()) return 0;
        try {
            return start(std::make_unique<FileSource>(readFile(resolveInside(assetDir, asset.text()))), options, true);
        } catch (const std::exception& error) {
            log::error("Som \"{}\": {}", asset.text(), error.what());
            clips.try_emplace(asset.value());
            return 0;
        }
    }

    Voice* find(VoiceId id) const {
        const auto found = std::ranges::find(voices, id, [](const auto& voice) { return voice->id; });
        return found == voices.end() ? nullptr : found->get();
    }
};

Audio::Audio(std::filesystem::path assetDir, Output output)
    : impl_(std::make_unique<Impl>(std::move(assetDir), output)) {}
Audio::~Audio() = default;

void Audio::setListener(Vec3 position, Vec3 forward) {
    impl_->listener = position;
    ma_engine_listener_set_position(&impl_->engine->handle, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&impl_->engine->handle, 0, forward.x, forward.y, forward.z);
}

VoiceId Audio::play(StringId asset, const SoundOptions& options) {
    if (asset.empty()) return 0;
    if (!options.loop && options.position && length(*options.position - impl_->listener) >= options.distance) return 0;
    if (options.group == VolumeGroup::Music) return impl_->stream(asset, options);
    const Clip* clip = impl_->clip(asset);
    if (!clip || !impl_->makeRoom()) return 0;
    return impl_->start(std::make_unique<ClipSource>(*clip), options, options.loop);
}
VoiceId Audio::play(std::vector<std::byte> file, const SoundOptions& options) {
    if (!impl_->makeRoom()) return 0;
    return impl_->start(std::make_unique<FileSource>(std::move(file)), options, true);
}

void Audio::stop(VoiceId id) {
    std::erase_if(impl_->voices, [&](const auto& voice) { return voice->id == id; });
}
void Audio::move(VoiceId id, Vec3 position) {
    if (Voice* voice = impl_->find(id)) ma_sound_set_position(&voice->sound, position.x, position.y, position.z);
}
void Audio::setVolume(VoiceId id, float volume) {
    if (Voice* voice = impl_->find(id)) ma_sound_set_volume(&voice->sound, volume);
}
void Audio::setPitch(VoiceId id, float pitch) {
    if (Voice* voice = impl_->find(id)) ma_sound_set_pitch(&voice->sound, std::clamp(pitch, 0.05f, 8.0f));
}
void Audio::pause(VoiceId id, bool paused) {
    Voice* voice = impl_->find(id);
    if (!voice) return;
    if (paused) ma_sound_stop(&voice->sound);
    else ma_sound_start(&voice->sound);
}
bool Audio::playing(VoiceId id) const {
    const Voice* voice = impl_->find(id);
    return voice && !ma_sound_at_end(&voice->sound);
}
std::optional<double> Audio::time(VoiceId id) const {
    Voice* voice = impl_->find(id);
    float seconds = 0;
    if (!voice || impl_->silent || ma_sound_at_end(&voice->sound) || ma_sound_get_cursor_in_seconds(&voice->sound, &seconds) != MA_SUCCESS)
        return std::nullopt;
    return seconds;
}

void Audio::playMusic(StringId asset, float volume) {
    if (asset == impl_->trackAsset) {
        if (impl_->track) ma_sound_set_volume(&impl_->track->sound, volume);
        return;
    }
    impl_->trackAsset = asset;
    impl_->fading = std::move(impl_->track);
    if (impl_->fading) ma_sound_stop_with_fade_in_milliseconds(&impl_->fading->sound, kMusicFade);
    if (asset.empty()) return;
    try {
        impl_->track = std::make_unique<Voice>(impl_->engine->handle, impl_->music.handle,
                                               std::make_unique<FileSource>(readFile(resolveInside(impl_->assetDir, asset.text()))),
                                               SoundOptions{.volume = volume, .loop = true}, kMusicFade);
    } catch (const std::exception& error) {
        log::error("Música \"{}\": {}", asset.text(), error.what());
    }
}

void Audio::setVolume(VolumeGroup group, float volume) {
    volume = std::clamp(volume, 0.0f, 1.0f);
    if (group == VolumeGroup::Master) ma_engine_set_volume(&impl_->engine->handle, volume);
    else ma_sound_group_set_volume(&impl_->groupOf(group), volume);
}

void Audio::update() {
    std::erase_if(impl_->voices, [](const auto& voice) { return ma_sound_at_end(&voice->sound) == MA_TRUE; });
    if (impl_->fading && !ma_sound_is_playing(&impl_->fading->sound)) impl_->fading.reset();
}

void Audio::render(std::span<float> samples) {
    ma_engine_read_pcm_frames(&impl_->engine->handle, samples.data(), samples.size() / 2, nullptr);
}

} // namespace eng
