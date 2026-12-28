#pragma once
#include <engine/core/math.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace eng {

// O tamanho de quem anda. Cada tamanho tem o seu mapa: onde uma pessoa passa, um gigante não passa.
struct WalkerSize {
    float radius = 0.5f;
    float height = 2;
    float step = 0.55f; // degrau que sobe
    float slope = 50;   // graus

    bool operator==(const WalkerSize&) const = default;
};

// Tudo o que barra em um pedaço do mundo.
struct Obstacles {
    struct Piece {
        uint32_t first = 0; // em points
        uint32_t count = 0;
        bool solid = false; // cheio por dentro; senão, é uma malha aberta
    };
    std::vector<Vec3> points; // três por triângulo
    std::vector<Piece> pieces;
};

// Um lugar do mapa: um retângulo de células sem obstáculos entre elas.
struct Place {
    int32_t tileX = 0;
    int32_t tileZ = 0;
    uint32_t region = 0;
    bool operator==(const Place&) const = default;
};

// Por onde dá para andar, em células quadradas agrupadas em ladrilhos. Cada ladrilho é calculado quando alguém
// precisa dele, e de novo se algo mudar ali. Vale para vários andares.
class WalkMap {
public:
    // Acrescenta o que há na área.
    using Source = std::function<void(const Box& area, Obstacles& found)>;

    static constexpr int kTile = 64;   // células por lado
    static constexpr int kRegion = 16; // no máximo, por lado de uma região

    struct Floor {
        float height = 0;
        float ceiling = 0;
        uint32_t region = 0;
    };
    struct Region { // células de x0 a x1 e de z0 a z1, sem incluir as últimas
        int32_t x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        float height = 0; // de uma das células
    };
    struct Tile {
        std::vector<uint32_t> first; // por coluna, em floors; tem uma a mais
        std::vector<Floor> floors;   // em cada coluna, de baixo para cima
        std::vector<Region> regions;
    };
    struct Cell {
        int32_t x = 0;
        int32_t z = 0;
        const Floor* floor = nullptr;
    };

    WalkMap(const WalkerSize& size, Source source);

    const WalkerSize& size() const { return size_; }
    float cellSize() const { return cell_; }

    void changed(const Box& area); // algo surgiu, sumiu ou mudou ali
    void clear() { tiles_.clear(); }

    // O chão mais próximo do ponto, que pode estar um pouco acima dele, como alguém no meio de um pulo.
    std::optional<Cell> locate(Vec3 point);
    Place placeOf(const Cell& cell) const;
    Vec3 center(const Cell& cell) const;

    // Dá para ir em linha reta, a partir do chão mais próximo de from?
    bool straight(Vec3 from, Vec3 to);

    const Tile& tile(int32_t x, int32_t z);
    const Floor* neighbour(const Floor& from, int32_t x, int32_t z); // o chão da célula vizinha, se der para passar
    std::span<const Floor> column(int32_t x, int32_t z);
    uint32_t built() const { return built_; } // ladrilhos calculados até hoje; para medir e dosar o trabalho

private:
    struct Column { // um sólido em uma célula
        uint32_t cell = 0;
        float bottom = 0;
        float top = 0;
        float floor = 0; // altura no centro da célula
        bool flat = false;
    };

    void build(Tile& tile, int32_t tileX, int32_t tileZ);
    void addSolids(const Obstacles& found, Vec3 origin, int side);
    void group(Tile& tile, int32_t tileX, int32_t tileZ) const;
    int32_t cellAt(float position) const;

    WalkerSize size_;
    Source source_;
    float cell_;
    int margin_; // células em volta do ladrilho que influem nele
    std::unordered_map<uint64_t, std::unique_ptr<Tile>> tiles_;
    uint32_t built_ = 0;
    std::vector<Column> solids_; // de build(), para reaproveitar a memória
};

} // namespace eng
