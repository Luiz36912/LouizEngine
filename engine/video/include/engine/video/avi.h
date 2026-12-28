#pragma once
#include <engine/core/types.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace eng {

// Um arquivo AVI aberto: diz onde está cada quadro e lê um por vez, sem carregar o resto.
class AviFile {
public:
    // Lança std::runtime_error se não for um AVI com vídeo. Um arquivo cortado vale até onde for.
    explicit AviFile(const std::filesystem::path& path);

    Extent2D size() const { return size_; }
    double frameRate() const { return frameRate_; }
    uint32_t frameCount() const { return static_cast<uint32_t>(frames_.size()); }
    const std::string& codec() const { return codec_; } // quatro letras, em maiúsculas: "MJPG"

    // Os bytes de um quadro. Vazio = igual ao anterior.
    std::vector<std::byte> frame(uint32_t index);

    double soundSeconds() const { return soundSeconds_; } // 0 = sem som
    std::vector<std::byte> sound(); // a trilha inteira, como um arquivo WAV ou MP3; vazia se não houver

private:
    struct Chunk {
        uint64_t start = 0;
        uint32_t size = 0;
    };
    struct Stream;
    void readList(uint64_t start, uint64_t end, int depth, std::vector<Stream>& streams);
    void read(uint64_t start, void* to, size_t size);

    std::ifstream file_;
    std::vector<Chunk> frames_;
    std::vector<Chunk> soundPieces_;
    std::vector<std::byte> soundFormat_; // o WAVEFORMATEX do arquivo
    Extent2D size_;
    double frameRate_ = 0;
    double soundSeconds_ = 0;
    std::string codec_;
};

} // namespace eng
