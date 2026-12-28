#pragma once
#include <engine/core/math.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// Pontos de x0 a x1 e de z0 a z1, sem incluir os últimos.
struct GridRect {
    uint32_t x0 = 0, z0 = 0, x1 = 0, z1 = 0;

    bool empty() const { return x0 >= x1 || z0 >= z1; }
    uint32_t width() const { return x1 - x0; }
    uint32_t depth() const { return z1 - z0; }
    size_t count() const { return empty() ? 0 : size_t{width()} * depth(); }
    bool operator==(const GridRect&) const = default;
};
GridRect join(const GridRect& a, const GridRect& b); // o menor que contém os dois

struct HeightRange {
    float low = 0;
    float high = 0;
};

// O relevo de um terreno: uma grade quadrada de alturas, com o chão e as plantas pintados em cada ponto. As
// posições são em relação ao centro. Cada quadrado são dois triângulos, divididos de (0, 0) a (1, 1).
class TerrainData {
public:
    static constexpr uint32_t kMinSide = 64;
    static constexpr uint32_t kMaxSide = 2048;
    static constexpr uint32_t kBlock = 16; // quadrados por lado de um bloco, a menor parte com altura mínima e máxima
    static constexpr uint32_t kChannels = 4;
    using Channels = std::array<uint8_t, kChannels>;

    // Plano, na altura 0, todo com o primeiro chão e sem plantas. side: quadrados por lado, uma potência de 2.
    // Lança std::invalid_argument.
    TerrainData(uint32_t side, float cell);

    uint32_t side() const { return side_; }
    uint32_t points() const { return side_ + 1; } // por lado
    float cell() const { return cell_; }          // tamanho de um quadrado
    float width() const { return static_cast<float>(side_) * cell_; }
    GridRect whole() const { return {0, 0, points(), points()}; }

    float height(uint32_t x, uint32_t z) const { return heights_[at(x, z)]; }
    Channels ground(uint32_t x, uint32_t z) const { return ground_[at(x, z)]; } // quanto de cada chão; somam 255
    Channels plants(uint32_t x, uint32_t z) const { return plants_[at(x, z)]; } // quantidade de cada planta
    std::span<const float> heights() const { return heights_; }                 // fileiras em x, uma para cada z
    std::span<const Channels> ground() const { return ground_; }
    std::span<const Channels> plants() const { return plants_; }

    // Depois de mudar qualquer ponto, chame changed().
    float& height(uint32_t x, uint32_t z) { return heights_[at(x, z)]; }
    Channels& ground(uint32_t x, uint32_t z) { return ground_[at(x, z)]; }
    Channels& plants(uint32_t x, uint32_t z) { return plants_[at(x, z)]; }
    void changed(const GridRect& area);

    // Número deste conteúdo; nenhum outro terreno tem o mesmo.
    uint64_t revision() const { return revision_; }
    // O que mudou desde uma revisão. Vazio = não se sabe: considere tudo.
    std::optional<GridRect> changedSince(uint64_t revision) const;

    bool contains(float x, float z) const;
    float heightAt(float x, float z) const; // a do triângulo; fora do terreno, a da borda
    Vec3 normalAt(float x, float z) const;  // suave
    Vec3 normal(uint32_t x, uint32_t z) const;
    std::array<float, kChannels> groundAt(float x, float z) const; // de 0 a 1
    std::array<float, kChannels> plantsAt(float x, float z) const;
    Vec3 place(uint32_t x, uint32_t z) const; // do ponto
    // Fração de path até o chão, por cima.
    std::optional<float> raycast(Vec3 from, Vec3 path) const;

    // Alturas dos blocos: no nível 0 têm kBlock quadrados por lado, e a cada nível, o dobro.
    uint32_t levels() const { return static_cast<uint32_t>(ranges_.size()); }
    HeightRange range(uint32_t level, uint32_t x, uint32_t z) const {
        return ranges_[level][size_t{z} * (side_ / kBlock >> level) + x];
    }

private:
    size_t at(uint32_t x, uint32_t z) const { return size_t{z} * points() + x; }
    void measure(const GridRect& area);
    struct Spot { // um lugar entre quatro pontos
        uint32_t x = 0, z = 0;
        float u = 0, v = 0;
    };
    Spot spot(float x, float z) const;
    std::array<float, kChannels> mix(const std::vector<Channels>& values, float x, float z) const;

    uint32_t side_;
    float cell_;
    std::vector<float> heights_;
    std::vector<Channels> ground_;
    std::vector<Channels> plants_;
    std::vector<std::vector<HeightRange>> ranges_;

    struct Change {
        uint64_t revision = 0;
        GridRect area;
    };
    uint64_t created_ = 0;
    uint64_t revision_ = 0;
    std::vector<Change> changes_; // as últimas
};

} // namespace eng
