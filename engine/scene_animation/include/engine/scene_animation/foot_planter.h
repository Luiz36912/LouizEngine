#pragma once
#include <engine/animation/legs.h>
#include <engine/scene/components.h>

#include <array>
#include <functional>
#include <optional>
#include <span>

namespace eng {

// O que há sob um pé.
struct GroundPoint {
    Vec3 position;
    Vec3 normal;
};

// Os pés de um personagem, de um quadro para outro.
class FootPlanter {
public:
    using Probe = std::function<std::optional<GroundPoint>(Vec3 from, Vec3 path)>;

    // place: do modelo na cena. facing: Model::rotation. sole: altura da sola no modelo em repouso.
    void update(const Rig& rig, const Feet& feet, const Transform& place, Quat facing, float sole, bool standing, float seconds,
                const Probe& ground, std::span<Mat3x4> nodes);

private:
    struct Foot {
        float raise = 0; // na cena, suavizados
        Vec3 normal{0, 1, 0};
    };
    std::array<Foot, 2> feet_;
    float hips_ = 0; // quanto o corpo desce para o pé mais baixo alcançar o chão
    bool started_ = false;
};

} // namespace eng
