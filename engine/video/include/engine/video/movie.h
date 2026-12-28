#pragma once
#include <engine/core/image.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

namespace eng {

// Um vídeo lido e decodificado em segundo plano, alguns quadros à frente de quem assiste.
// AVI com imagem MJPG ou Cinepak. As funções são para uma só thread.
class Movie {
public:
    enum class State { Opening, Ready, Failed }; // com problema: o motivo já foi para o log

    // loop: recomeça quando termina, sem parar.
    explicit Movie(std::filesystem::path file, bool loop = false);
    ~Movie();
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;

    State state() const;

    // Só com Ready:
    Extent2D size() const;
    double seconds() const; // de uma volta: até o fim da imagem e do som
    std::vector<std::byte> takeSound(); // WAV ou MP3 inteiro, uma vez; vazio se não houver som
    // A imagem deste momento, contado desde o começo da primeira volta. nullptr se ainda é a mesma da última chamada.
    // O tempo só avança. Vale até a próxima chamada.
    const ImageData* imageAt(double time);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Lança std::runtime_error dizendo por que o arquivo não serve.
void checkMovie(const std::filesystem::path& file);

} // namespace eng
