#pragma once
#include <engine/assets/glb.h>
#include <engine/assets/rig.h>
#include <engine/core/image.h>
#include <engine/core/math.h>
#include <engine/ragdoll/ragdoll_plan.h>
#include <engine/scene/components.h>
#include <engine/scene_renderer/scene_renderer.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace eng {

// Um arquivo lido e pronto para ir à placa de vídeo.
struct LoadedFile {
    ModelData model;
    std::vector<std::optional<ImageData>> images; // de model, só as que ele usa
    std::vector<std::optional<PackedImage>> packed; // no lugar das de cor que são grandes
    std::vector<Vec3> reach;                      // de cada parte, com rig
    Bounds bounds;
    std::vector<Mat3x4> bones; // da pose de repouso
    std::vector<Vec4> spheres;     // de cada osso, em volta dos vértices que o seguem: centro, no espaço da malha, e raio; negativo = nenhum
    std::vector<float> shapeReach; // de cada forma, o quanto ela mais afasta um vértice
    std::optional<RagdollPlan> ragdoll;

    ImageData image; // se for uma imagem
    std::string error; // vazio se deu certo
    size_t bytes() const; // que irão para a placa
};

// Lê modelos e imagens em outras linhas de execução.
class AssetLoader {
public:
    enum class Kind { Model, Color, Data }; // as imagens de cor têm as bordas transparentes espalhadas
    struct Job {
        Kind kind{};
        StringId asset;
        bool operator==(const Job&) const = default;
    };

    AssetLoader(std::filesystem::path folder, bool pack) : folder_(std::move(folder)), pack_(pack) {} // pack: a placa lê PackedImage
    ~AssetLoader();
    AssetLoader(const AssetLoader&) = delete;
    AssetLoader& operator=(const AssetLoader&) = delete;

    void request(const Job& job);
    std::optional<std::pair<Job, LoadedFile>> take(); // um dos prontos
    LoadedFile now(const Job& job); // aqui mesmo, ou esperando se já estiver sendo lido

private:
    LoadedFile read(const Job& job) const;
    void packLarge(LoadedFile& file) const;
    void run();

    std::filesystem::path folder_;
    bool pack_ = false;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable finished_;
    std::deque<Job> jobs_;
    std::vector<Job> reading_;
    std::deque<std::pair<Job, LoadedFile>> ready_;
    bool stop_ = false;
    std::vector<std::thread> threads_; // só depois do primeiro pedido
};

} // namespace eng
