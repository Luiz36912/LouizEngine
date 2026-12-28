#pragma once
#include <engine/core/json.h>
#include <engine/ecs/world.h>
#include <engine/scene/objects.h>
#include <engine/scene/registry.h>
#include <engine/streaming/parts.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace eng {

// Monta partes do mundo em outra linha de execução, para o jogo não parar enquanto isso. O que sai dela só precisa ser
// passado para o mundo com adopt(), o que é rápido.
class PartBuilder {
public:
    using Prepare = std::function<void(World& part)>; // roda na outra linha
    struct Options {
        Prepare prepare;       // o que mais pode ser adiantado, como as formas da física
        bool describe = false; // preencher Built::fresh
    };
    struct Job {
        uint32_t part = 0;
        uint32_t serial = 0; // devolvido em Built, para reconhecer um pedido que já não vale
        PartPlan plan;
    };
    struct Built {
        uint32_t part = 0;
        uint32_t serial = 0;
        World world;
        std::vector<Json> fresh; // saveEntity() de cada entidade, na ordem do arquivo
        std::string error;       // vazio se deu certo
    };

    // Todos devem viver mais que este objeto e não mudar.
    PartBuilder(const Registry& registry, const std::map<std::string, std::string>& scenes, const ObjectLibrary& objects, Options options);
    ~PartBuilder();
    PartBuilder(const PartBuilder&) = delete;
    PartBuilder& operator=(const PartBuilder&) = delete;

    void request(Job job);
    std::vector<Built> take();         // os que ficaram prontos
    Built build(const Job& job) const; // já, nesta linha de execução
    void forget();                     // descarta os pedidos e o que está pronto: a cena é outra

private:
    void run();

    const Registry& registry_;
    const std::map<std::string, std::string>& scenes_;
    const ObjectLibrary& objects_;
    Options options_;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::vector<Built> built_;
    uint32_t round_ = 0; // cresce em forget()
    bool stop_ = false;
    std::thread thread_; // só depois do primeiro pedido
};

} // namespace eng
