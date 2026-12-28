#pragma once
#include <engine/core/bytes.h>
#include <engine/ecs/world.h>
#include <engine/scene/components.h>
#include <engine/scene/registry.h>

#include <array>
#include <cstdint>
#include <deque>
#include <span>
#include <unordered_map>
#include <vector>

namespace eng {

// Recebe o que ReplicationServer envia. As posições não mudam na hora: ficam
// guardadas e interpolate() as aplica com pequeno atraso, sem trancos.
class ReplicationClient {
public:
    // world deve ter a mesma cena do servidor. sendInterval: ticks entre envios.
    ReplicationClient(World& world, const Registry& registry, uint32_t sendInterval);

    struct Range { // de números de rede
        uint32_t first = 0;
        uint32_t count = 0;
    };
    void restart(std::vector<Range> parts = {}); // o mundo tem outra cena; parts: como em ReplicationServer
    // A parte entrou no mundo, como no arquivo. O que o servidor enviou até o passo tick é de antes disso.
    void openPart(size_t part, std::span<const Entity> entities, uint32_t tick);
    void closePart(size_t part, uint32_t tick); // já foi destruída, com o que estava preso a ela

    // Dados de um Update enviado no passo tick. Devolve false se estiver corrompido.
    bool apply(ByteReader& in, uint32_t tick);

    // Posiciona tudo como estava no servidor em tick, que pode ser fracionário.
    void interpolate(double tick);

    Entity find(uint32_t networkId) const; // inválida se ainda não chegou

    // Quem chama passa a controlar o Transform destas entidades: o personagem e o veículo que ele dirige; 0 = nenhum.
    void setPredicted(uint32_t person, uint32_t vehicle = 0) { predicted_ = {person, vehicle}; }

private:
    // Os valores de um componente ao longo do tempo do servidor, para mostrar os do meio.
    template <class T>
    struct Track {
        struct Sample {
            double tick = 0;
            T value;
        };
        struct Between { // from == to quando não há o que misturar
            const T* from = nullptr;
            const T* to = nullptr;
            float amount = 1;
        };
        std::deque<Sample> samples;

        void add(const T& previous, const T& next, double tick, double sendInterval);
        void jump(const T& next, double tick) { samples.assign(1, {tick, next}); }
        Between at(double tick); // from nulo: nada a mostrar ainda
    };
    struct Record {
        Entity entity;
        uint32_t version = 0;
        uint32_t parent = 0; // número de rede
        bool moved = false;  // parent acabou de mudar
        uint32_t since = 0;  // o que é deste passo ou anterior não vale
        Track<Transform> places;
        Track<ScriptPose> poses;
        Track<ScriptShapes> shapes;

        void forgetPast() {
            places.samples.clear();
            poses.samples.clear();
            shapes.samples.clear();
        }
    };

    bool applyState(uint32_t id, Record& record, bool created, std::span<const std::byte> state, uint32_t tick);
    bool placeChildren();
    // Para o que um script dá pronto e a tela mistura, como a pose. worn: o que a entidade tinha antes deste pacote.
    template <class T>
    void keep(Track<T>& track, Entity entity, const T& worn, bool present, bool included, uint32_t tick);
    template <class T>
    void show(Track<T>& track, Entity entity, double tick);

    World& world_;
    const Registry& registry_;
    size_t transformType_, poseType_, shapesType_;
    uint32_t sendInterval_;
    std::array<uint32_t, 2> predicted_{};
    std::unordered_map<uint32_t, Record> records_;
    std::vector<Range> parts_;
    std::vector<bool> open_; // por parte
    std::vector<uint32_t> orphans_; // o pai mudou e talvez ainda não tenha chegado
};

} // namespace eng
