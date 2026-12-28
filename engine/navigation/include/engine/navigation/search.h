#pragma once
#include <engine/navigation/map.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace eng {

struct Path {
    std::vector<Vec3> points; // no chão, sem o ponto de partida; vazio = não há por onde
    bool complete = false;    // chega ao destino; senão, vai até o mais perto que dá
};

// Procura o caminho mais curto entre dois pontos. Pode ser feito aos poucos, para não atrasar um quadro.
class PathSearch {
public:
    // O mapa precisa continuar o mesmo até o fim: se mudar, comece de novo.
    void start(WalkMap& map, Vec3 from, Vec3 to);
    // Trabalha até gastar effort, que diminui. true = terminou.
    bool advance(int& effort);
    Path take(); // depois de terminar

    static constexpr int kTileEffort = 200; // calcular um ladrilho; visitar uma região vale 1

private:
    struct Node {
        Place place;
        uint32_t parent = UINT32_MAX;
        Vec3 entry;      // por onde se entrou, no chão
        Vec3 left, right; // a passagem entre o anterior e este
        float cost = 0;
        bool closed = false;
    };
    struct Open {
        float total = 0;
        float cost = 0;
        uint32_t node = 0;
    };
    struct PlaceHash {
        size_t operator()(const Place& place) const {
            uint64_t hash = static_cast<uint32_t>(place.tileX) * 0x9E3779B97F4A7C15u;
            hash = (hash ^ static_cast<uint32_t>(place.tileZ)) * 0xC2B2AE3D27D4EB4Fu;
            hash = (hash ^ place.region) * 0x165667B19E3779F9u;
            return static_cast<size_t>(hash ^ hash >> 32);
        }
    };

    // Para cada passagem de um lugar a outro: use(lugar, ponta esquerda, ponta direita).
    template <class F>
    void eachExit(const Place& place, F&& use);
    bool isolated(int& effort); // o destino fica em um lugar pequeno e separado?
    void visit(uint32_t index);
    void reach(uint32_t from, const Place& place, Vec3 left, Vec3 right);

    WalkMap* map_ = nullptr;
    Vec3 from_;
    Vec3 to_;
    Place goal_;
    bool done_ = true;
    bool checked_ = false;  // isolated() já respondeu
    bool isolated_ = false;
    uint32_t visited_ = 0;
    uint32_t useless_ = 0; // visitas seguidas sem chegar mais perto
    bool detour_ = false;  // a posição está fora do chão: antes de tudo, vai até from_
    std::vector<Node> nodes_;
    std::vector<Open> open_; // pilha de prioridade
    std::unordered_map<Place, uint32_t, PlaceHash> known_;
    uint32_t best_ = 0; // o mais perto do destino até agora
    float bestDistance_ = 0;
    bool arrived_ = false;
};

// De uma vez.
Path findPath(WalkMap& map, Vec3 from, Vec3 to);

} // namespace eng
