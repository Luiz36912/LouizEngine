#include <engine/video_player/video_player.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace eng {

VideoPlayer::VideoPlayer(rhi::Device& device, Audio* audio, const std::filesystem::path& assetDir, std::string asset, const VideoOptions& options)
    : device_(device), audio_(audio), asset_(std::move(asset)), options_(options) {
    try {
        movie_.emplace(resolveInside(assetDir, asset_), options.loop);
    } catch (const std::exception& error) {
        log::error("Vídeo \"{}\": {}", asset_, error.what());
        ended_ = true;
    }
}

VideoPlayer::~VideoPlayer() {
    if (audio_) audio_->stop(voice_);
    if (texture_) device_.destroy(texture_);
}

void VideoPlayer::startSound() {
    if (!audio_ || sound_.empty()) return;
    audio_->stop(std::exchange(voice_, 0));
    try {
        voice_ = audio_->play(options_.loop ? sound_ : std::move(sound_),
                              {.volume = options_.volume, .position = options_.position, .distance = options_.distance, .group = options_.group});
    } catch (const std::exception& error) {
        log::error("Som do vídeo \"{}\": {}", asset_, error.what());
        sound_.clear();
    }
}

void VideoPlayer::update(double seconds) {
    if (ended_) return;
    if (movie_->state() == Movie::State::Opening) return;
    if (movie_->state() == Movie::State::Failed) {
        ended_ = true;
        return;
    }
    if (!texture_) {
        const ImageData* first = movie_->imageAt(0);
        if (!first) return;
        texture_ = device_.createTexture(*first, {.mipmaps = false});
        sound_ = movie_->takeSound();
        startSound();
        return;
    }

    time_ += seconds;
    if (voice_ != 0)
        if (const std::optional<double> heard = audio_->time(voice_)) {
            const double gap = *heard - time_;
            time_ += std::abs(gap) > 0.25 ? gap : gap * 0.05; // aos poucos, para a imagem não dar trancos
        }
    if (time_ >= movie_->seconds()) {
        if (!options_.loop) {
            time_ = movie_->seconds();
            ended_ = true;
        } else {
            time_ = std::fmod(time_, movie_->seconds());
            turns_ += 1;
            startSound();
        }
    }
    if (const ImageData* image = movie_->imageAt(turns_ * movie_->seconds() + time_)) fresh_ = image;
}

void VideoPlayer::upload(rhi::CommandList& commands) {
    if (const ImageData* image = std::exchange(fresh_, nullptr)) commands.updateTexture(texture_, 0, 0, *image);
}

void VideoPlayer::place(Vec3 position, float volume) {
    options_.position = position;
    options_.volume = volume;
    if (!audio_ || voice_ == 0) return;
    audio_->move(voice_, position);
    audio_->setVolume(voice_, volume);
}

} // namespace eng
