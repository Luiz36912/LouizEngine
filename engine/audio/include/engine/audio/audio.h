#pragma once
#include <engine/core/math.h>
#include <engine/core/string_id.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace eng {

using VoiceId = uint32_t; // 0 = nenhuma

enum class VolumeGroup { Master, Effects, Music, Voices }; // Master vale para todos

struct SoundOptions {
    float volume = 1;
    float pitch = 1; // 2 = uma oitava acima, na metade do tempo
    bool loop = false;
    std::optional<Vec3> position; // vazio = igual nos dois ouvidos
    float distance = 40;          // com posição: a partir daqui não se ouve
    VolumeGroup group = VolumeGroup::Effects; // Music é lida aos poucos e não dá lugar a outro som
};

// Efeitos com posição no espaço e música. Lê WAV, MP3 e FLAC da pasta de assets, uma
// vez cada. Arquivo com problema vira aviso no log e silêncio. Uso em uma só thread.
class Audio {
public:
    enum class Output {
        Device, // caixa de som ou fone padrão; sem nenhum, segue mudo
        Manual, // só o que for pedido em render(), para testes e gravação
    };

    Audio(std::filesystem::path assetDir, Output output);
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Posição de quem ouve; forward unitário.
    void setListener(Vec3 position, Vec3 forward);

    // Devolve 0 se não puder tocar. Com vozes demais, a mais antiga é interrompida.
    VoiceId play(StringId asset, const SoundOptions& options = {});
    // Um arquivo inteiro que já está na memória, decodificado aos poucos: falas e trilhas longas. Lança
    // std::runtime_error se não for WAV, MP3 ou FLAC.
    VoiceId play(std::vector<std::byte> file, const SoundOptions& options = {});
    void stop(VoiceId voice); // números antigos são ignorados
    void move(VoiceId voice, Vec3 position);
    void setVolume(VoiceId voice, float volume);
    void setPitch(VoiceId voice, float pitch);
    void pause(VoiceId voice, bool paused); // continua de onde parou
    bool playing(VoiceId voice) const;
    std::optional<double> time(VoiceId voice) const; // segundos já tocados; vazio se terminou ou se não há saída de som

    // Em repetição, trocando a atual com suavidade. Asset vazio silencia.
    void playMusic(StringId asset, float volume = 1);

    void setVolume(VolumeGroup group, float volume); // 0 a 1
    void update();                                   // uma vez por quadro: libera o que terminou

    // Só em Manual: próximas amostras estéreo intercaladas, a 48000 por segundo.
    void render(std::span<float> samples);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
