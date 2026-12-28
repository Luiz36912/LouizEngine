#pragma once
#include <engine/audio/audio.h>
#include <engine/core/math.h>
#include <engine/core/types.h>
#include <engine/rhi/device.h>
#include <engine/video/movie.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace eng {

struct VideoOptions {
    bool loop = false;
    float volume = 1;
    std::optional<Vec3> position; // de onde vem o som; vazio = igual nos dois ouvidos
    float distance = 30;          // com posição: a partir daqui não se ouve
    VolumeGroup group = VolumeGroup::Effects;
};

// Um vídeo tocando, com a imagem em uma textura. O som manda no tempo: a imagem o acompanha.
class VideoPlayer {
public:
    // device e audio devem viver mais que este objeto; audio pode ser nullptr. Começa sozinho quando estiver pronto.
    VideoPlayer(rhi::Device& device, Audio* audio, const std::filesystem::path& assetDir, std::string asset, const VideoOptions& options = {});
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&) = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    void update(double seconds);           // uma vez por quadro, com o tempo que passou
    void upload(rhi::CommandList& commands); // depois, antes de desenhar: envia a imagem nova, se houver
    void place(Vec3 position, float volume); // do som

    const std::string& asset() const { return asset_; }
    rhi::TextureHandle texture() const { return texture_; } // vazia até a primeira imagem
    Extent2D size() const { return movie_ ? movie_->size() : Extent2D{}; } // idem
    double time() const { return time_; } // na volta atual
    bool ended() const { return ended_; } // nunca com loop, a não ser que o arquivo tenha problema
    bool hasSound() const { return !sound_.empty() || voice_ != 0; }

private:
    void startSound();

    rhi::Device& device_;
    Audio* audio_;
    std::string asset_;
    VideoOptions options_;
    std::optional<Movie> movie_; // vazio se o nome do arquivo não servir
    rhi::TextureHandle texture_;
    const ImageData* fresh_ = nullptr; // ainda não enviada
    std::vector<std::byte> sound_;
    VoiceId voice_ = 0;
    double time_ = 0;
    double turns_ = 0; // já terminadas
    bool ended_ = false;
};

} // namespace eng
