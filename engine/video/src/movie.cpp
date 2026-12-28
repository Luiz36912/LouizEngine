#include <engine/video/movie.h>

#include <engine/core/file.h>
#include <engine/core/log.h>
#include <engine/platform/image.h>
#include <engine/video/avi.h>
#include <engine/video/cinepak.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <format>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace eng {
namespace {

constexpr size_t kAhead = 4; // quadros prontos

class FrameDecoder {
public:
    explicit FrameDecoder(const AviFile& file) : size_(file.size()) {
        const std::string& codec = file.codec();
        if (codec == "CVID") cinepak_.emplace(size_);
        else if (codec != "MJPG" && codec != "JPEG")
            throw std::runtime_error(std::format("imagem em \"{}\"; converta para MJPG, como em docs/videos.md", codec));
    }
    bool independent() const { return !cinepak_; } // dá para pular quadros

    void read(const std::vector<std::byte>& data) {
        if (data.empty()) return;
        if (cinepak_) cinepak_->decode(data);
        else decodeJpeg(data, size_, image_);
    }
    const ImageData& image() const { return cinepak_ ? cinepak_->image() : image_; }

private:
    Extent2D size_;
    std::optional<CinepakDecoder> cinepak_;
    ImageData image_;
};

} // namespace

struct Movie::Impl {
    struct Picture {
        uint64_t number = 0; // contando todas as voltas
        ImageData image;
    };

    std::filesystem::path path;
    bool loop = false;
    std::atomic<State> state = State::Opening;

    // Escritos antes de Ready:
    Extent2D size;
    double frameRate = 1;
    uint64_t turn = 1; // quadros por volta, contando os que esperam o fim do som
    std::vector<std::byte> sound;

    std::mutex mutex;
    std::condition_variable room;
    std::deque<Picture> ready;
    std::vector<ImageData> spare; // para não pedir memória a cada quadro
    uint64_t wanted = 0;          // o quadro de agora, para quem assiste
    bool stop = false;

    Picture shown;
    std::thread thread; // por último: usa o resto

    void run() {
        try {
            AviFile file(path);
            FrameDecoder decoder(file);
            size = file.size();
            frameRate = file.frameRate();
            const uint64_t count = file.frameCount();
            turn = std::max(count, static_cast<uint64_t>(std::ceil(file.soundSeconds() * frameRate - 0.01)));
            sound = file.sound();
            bool complained = false;
            for (uint64_t number = 0; loop || number < count;) {
                uint64_t now = 0;
                {
                    std::unique_lock lock(mutex);
                    room.wait(lock, [&] { return stop || ready.size() < kAhead; });
                    if (stop) return;
                    now = wanted;
                    if (decoder.independent() && wanted > number) number = loop ? wanted : std::min(wanted, count - 1);
                }
                if (number % turn >= count) { // só o som ainda toca
                    number += turn - number % turn;
                    continue;
                }
                try {
                    decoder.read(file.frame(static_cast<uint32_t>(number % turn)));
                } catch (const std::runtime_error& error) { // um quadro ruim não acaba com o vídeo
                    if (!std::exchange(complained, true)) log::warn("Vídeo \"{}\", quadro {}: {}", toUtf8(path.filename()), number % turn, error.what());
                }
                if (number == 0 || number >= now) push(number, decoder.image()); // atrasado, corre até o de agora
                ++number;
            }
        } catch (const std::exception& error) {
            log::error("Vídeo \"{}\": {}", toUtf8(path.filename()), error.what());
            state = State::Failed;
        }
    }

    void push(uint64_t number, const ImageData& image) {
        if (image.rgba.empty()) throw std::runtime_error("o primeiro quadro não pôde ser lido");
        Picture picture{number, {}};
        {
            const std::scoped_lock lock(mutex);
            if (!spare.empty()) {
                picture.image = std::move(spare.back());
                spare.pop_back();
            }
        }
        picture.image = image;
        {
            const std::scoped_lock lock(mutex);
            ready.push_back(std::move(picture));
        }
        state = State::Ready;
    }
};

Movie::Movie(std::filesystem::path file, bool loop) : impl_(std::make_unique<Impl>()) {
    impl_->path = std::move(file);
    impl_->loop = loop;
    impl_->thread = std::thread([impl = impl_.get()] { impl->run(); });
}

Movie::~Movie() {
    {
        const std::scoped_lock lock(impl_->mutex);
        impl_->stop = true;
    }
    impl_->room.notify_one();
    impl_->thread.join();
}

Movie::State Movie::state() const { return impl_->state; }
Extent2D Movie::size() const { return impl_->size; }
double Movie::seconds() const { return static_cast<double>(impl_->turn) / impl_->frameRate; }
std::vector<std::byte> Movie::takeSound() { return std::exchange(impl_->sound, {}); }

const ImageData* Movie::imageAt(double time) {
    Impl& self = *impl_;
    const auto number = static_cast<uint64_t>(std::max(time, 0.0) * self.frameRate + 1e-6);
    bool changed = false;
    {
        const std::scoped_lock lock(self.mutex);
        self.wanted = number;
        while (!self.ready.empty() && self.ready.front().number <= number) {
            if (!self.shown.image.rgba.empty()) self.spare.push_back(std::move(self.shown.image));
            self.shown = std::move(self.ready.front());
            self.ready.pop_front();
            changed = true;
        }
    }
    if (changed) self.room.notify_one();
    return changed ? &self.shown.image : nullptr;
}

void checkMovie(const std::filesystem::path& path) {
    AviFile file(path);
    FrameDecoder decoder(file);
    decoder.read(file.frame(0));
    if (decoder.image().rgba.empty()) throw std::runtime_error("o primeiro quadro está vazio");
}

} // namespace eng
