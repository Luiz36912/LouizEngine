#pragma once
#include <engine/core/math.h>
#include <engine/ecs/world.h>
#include <engine/scene_2d/components.h>

#include <cstdint>
#include <vector>

namespace eng {

// Que quadro de uma animação aparece depois de um tempo.
uint32_t frameAt(uint32_t first, uint32_t count, float speed, bool loop, float seconds);

// Passa os quadros das entidades com Sprite. Só aparência.
class SpritePlayer {
public:
    void update(World& world, float seconds); // uma vez por quadro

    struct Look {
        uint32_t frame = 0; // a partir de 0
        bool flip = false;
    };
    // right e up: os da câmera, para saber de que lado se vê quem anda.
    Look look(const World& world, Entity entity, const Sprite& sprite, Vec3 right, Vec3 up) const;

private:
    struct State {
        uint32_t generation = 0;
        bool started = false;
        uint32_t first = 0; // o que está tocando
        uint32_t count = 0;
        uint32_t times = 0; // de Sprite ou de SpriteGait
        bool acting = false;
        float seconds = 0; // desde que começou
        Vec3 position; // no quadro anterior, para estimar a velocidade
        Vec3 velocity; // suave
        Vec3 heading{1, 0, 0}; // para onde anda
    };
    void walk(const World& world, Entity entity, const Sprite& sprite, const SpriteGait& gait, State& state, float seconds);

    std::vector<State> states_; // por Entity::index
};

} // namespace eng
