#pragma once
#include <engine/core/math.h>

#include <functional>
#include <span>

namespace eng {

// Alguém por perto, visto de cima.
struct Neighbour {
    Vec3 position;
    Vec3 velocity;
    float radius = 0.5f;
    bool yields = false; // também desvia: cada um faz metade
};

// A velocidade mais parecida com wanted que não esbarra em ninguém logo adiante. free diz se dá para andar
// em linha reta até um ponto; só é consultada quando há alguém no caminho.
Vec3 avoid(Vec3 position, Vec3 velocity, float radius, Vec3 wanted, std::span<const Neighbour> others,
           const std::function<bool(Vec3)>& free);

} // namespace eng
