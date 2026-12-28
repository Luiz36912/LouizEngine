#pragma once
#include <engine/ecs/world.h>
#include <engine/particles/emitter.h>
#include <engine/scene/components.h>

#include <cstdint>
#include <functional>
#include <span>
#include <unordered_map>
#include <vector>

namespace eng {

// Simula as entidades com Particles. O que já saiu termina a vida mesmo que a entidade suma. Só aparência: cada
// computador sorteia as suas e a física não participa.
class SceneParticles {
public:
    using Places = std::function<Transform(Entity)>;

    struct Cloud { // as partículas de uma entidade
        Particles look;
        ParticleMotion motion;
        std::span<const Particle> particles; // vale até o próximo update()
        Sphere bounds;
    };

    void update(World& world, float seconds, const Places& place); // uma vez por quadro
    std::span<const Cloud> clouds() const { return clouds_; }            // sem as vazias

private:
    struct State {
        Emitter emitter;
        Particles settings; // as últimas, para o que restar depois que a entidade sumir
        uint32_t times = 0;
        bool used = false;
    };

    std::unordered_map<uint64_t, State> states_; // por índice e geração da entidade
    std::vector<Cloud> clouds_;
    const World* world_ = nullptr;
};

} // namespace eng
