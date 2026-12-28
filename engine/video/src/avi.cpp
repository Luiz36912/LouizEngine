#include <engine/video/avi.h>

#include <engine/core/bytes.h>
#include <engine/core/file.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <format>
#include <ios>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace eng {
namespace {

constexpr size_t kMaxChunks = 4'000'000; // mais de um dia de vídeo
constexpr uint32_t kMaxSide = 8192;
constexpr uint16_t kMp3 = 0x55;

uint32_t word(const std::byte* at) {
    return std::to_integer<uint32_t>(at[0]) | std::to_integer<uint32_t>(at[1]) << 8 | std::to_integer<uint32_t>(at[2]) << 16 |
           std::to_integer<uint32_t>(at[3]) << 24;
}
uint32_t half(const std::byte* at) { return word(std::array{at[0], at[1], std::byte{}, std::byte{}}.data()); }

std::string letters(const std::byte* at) {
    std::string text;
    for (int i = 0; i < 4; ++i) text += static_cast<char>(at[i]);
    return text;
}

} // namespace

struct AviFile::Stream {
    std::string kind; // "vids", "auds"
    uint32_t scale = 0;
    uint32_t rate = 0;
    std::vector<std::byte> format;
    std::vector<Chunk> chunks;
};

void AviFile::read(uint64_t start, void* to, size_t size) {
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(start));
    file_.read(static_cast<char*>(to), static_cast<std::streamsize>(size));
    if (!file_) throw std::runtime_error("erro ao ler o vídeo");
}

void AviFile::readList(uint64_t start, uint64_t end, int depth, std::vector<Stream>& streams) {
    size_t total = 0;
    for (uint64_t at = start; at + 8 <= end;) {
        std::array<std::byte, 12> header{};
        read(at, header.data(), at + 12 <= end ? 12 : 8);
        const std::string name = letters(header.data());
        const uint64_t body = at + 8;
        const uint32_t declared = word(header.data() + 4);
        const uint64_t size = std::min<uint64_t>(declared, end - body); // o arquivo pode estar cortado
        const bool list = name == "LIST" || name == "RIFF"; // acima de 1 GB há mais de um RIFF
        if (list && size >= 4) {
            const std::string kind = letters(header.data() + 8);
            if (kind == "strl") streams.emplace_back();
            if (depth < 6 && (name == "RIFF" || kind == "hdrl" || kind == "strl" || kind == "movi" || kind == "rec "))
                readList(body + 4, body + size, depth + 1, streams);
        } else if (name == "strh" && size >= 28 && !streams.empty()) {
            std::array<std::byte, 28> fields{};
            read(body, fields.data(), fields.size());
            streams.back().kind = letters(fields.data());
            streams.back().scale = word(fields.data() + 20);
            streams.back().rate = word(fields.data() + 24);
        } else if (name == "strf" && !streams.empty()) {
            streams.back().format.resize(static_cast<size_t>(std::min<uint64_t>(size, 4096)));
            read(body, streams.back().format.data(), streams.back().format.size());
        } else if (std::isdigit(static_cast<unsigned char>(name[0])) && std::isdigit(static_cast<unsigned char>(name[1]))) {
            const size_t stream = static_cast<size_t>(name[0] - '0') * 10 + static_cast<size_t>(name[1] - '0');
            const std::string_view type = std::string_view(name).substr(2);
            const bool mine = stream < streams.size() &&
                              (streams[stream].kind == "vids" ? type == "dc" || type == "db" : streams[stream].kind == "auds" && type == "wb");
            if (mine && size == declared) {
                if (++total > kMaxChunks) throw std::runtime_error("vídeo longo demais");
                streams[stream].chunks.push_back({body, declared});
            }
        }
        at = body + size + (size & 1);
    }
}

AviFile::AviFile(const std::filesystem::path& path) : file_(path, std::ios::binary) {
    if (!file_) throw std::runtime_error("não foi possível abrir " + toUtf8(path));
    const uint64_t end = std::filesystem::file_size(path);
    std::array<std::byte, 12> header{};
    if (end >= header.size()) read(0, header.data(), header.size());
    if (letters(header.data()) != "RIFF" || letters(header.data() + 8) != "AVI ") throw std::runtime_error("não é um arquivo AVI");

    std::vector<Stream> streams;
    readList(0, end, 0, streams);
    const auto find = [&](std::string_view kind, size_t format) {
        return std::ranges::find_if(streams, [&](const Stream& stream) {
            return stream.kind == kind && stream.format.size() >= format && !stream.chunks.empty();
        });
    };
    const auto video = find("vids", 20);
    if (video == streams.end()) throw std::runtime_error("o arquivo não tem vídeo");
    const auto side = [&](size_t at) { return static_cast<uint32_t>(std::abs(static_cast<int64_t>(static_cast<int32_t>(word(video->format.data() + at))))); };
    size_ = {side(4), side(8)};
    if (size_.empty() || size_.width > kMaxSide || size_.height > kMaxSide) throw std::runtime_error("tamanho de imagem inválido");
    frameRate_ = video->scale > 0 ? static_cast<double>(video->rate) / video->scale : 0;
    if (!(frameRate_ >= 0.1 && frameRate_ <= 1000)) throw std::runtime_error("quadros por segundo inválidos");
    codec_ = letters(video->format.data() + 16);
    for (char& c : codec_) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    frames_ = std::move(video->chunks);

    const auto sound = find("auds", 16);
    if (sound == streams.end()) return;
    uint64_t bytes = 0;
    for (const Chunk& piece : sound->chunks) bytes += piece.size;
    const uint32_t perSecond = word(sound->format.data() + 8);
    if (perSecond == 0 || bytes == 0 || bytes > UINT32_MAX / 2) return;
    soundSeconds_ = static_cast<double>(bytes) / perSecond;
    soundFormat_ = std::move(sound->format);
    soundPieces_ = std::move(sound->chunks);
}

std::vector<std::byte> AviFile::frame(uint32_t index) {
    const Chunk& chunk = frames_.at(index);
    std::vector<std::byte> data(chunk.size);
    if (!data.empty()) read(chunk.start, data.data(), data.size());
    return data;
}

std::vector<std::byte> AviFile::sound() {
    if (soundPieces_.empty()) return {};
    size_t bytes = 0;
    for (const Chunk& piece : soundPieces_) bytes += piece.size;
    ByteWriter header;
    if (half(soundFormat_.data()) != kMp3) {
        const auto tag = [&](std::string_view name) { header.bytes(std::as_bytes(std::span(name))); };
        const size_t format = soundFormat_.size() & ~size_t{1};
        tag("RIFF");
        header.u32(static_cast<uint32_t>(20 + format + bytes));
        tag("WAVEfmt ");
        header.u32(static_cast<uint32_t>(format));
        header.bytes(std::span(soundFormat_).first(format));
        tag("data");
        header.u32(static_cast<uint32_t>(bytes));
    }
    std::vector<std::byte> result(header.size() + bytes);
    std::ranges::copy(header.data(), result.begin());
    size_t at = header.size();
    for (const Chunk& piece : soundPieces_) {
        if (piece.size > 0) read(piece.start, result.data() + at, piece.size);
        at += piece.size;
    }
    return result;
}

} // namespace eng
