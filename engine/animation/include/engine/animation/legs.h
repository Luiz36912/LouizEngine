#pragma once
#include <engine/assets/rig.h>

#include <cstdint>
#include <optional>
#include <span>

namespace eng {

struct Leg { // nós do esqueleto
    uint32_t hip = 0;  // começo da coxa
    uint32_t knee = 0; // começo da canela
    uint32_t foot = 0; // tornozelo
};
// A perna que termina neste nó. Vazia se ele não existir ou não depender de outros dois.
std::optional<Leg> findLeg(const Rig& rig, StringId foot);

// Move um nó e os que dependem dele. nodes e tudo mais: no espaço do modelo.
void moveBranch(const Rig& rig, std::span<Mat3x4> nodes, uint32_t from, Quat turn, Vec3 pivot, Vec3 shift);
// Dobra a perna para o tornozelo chegar a goal, ou o mais perto que ela alcança, e gira o pé por turn. O joelho dobra
// para onde já dobrava; com a perna reta, para front.
void bendLeg(const Rig& rig, std::span<Mat3x4> nodes, const Leg& leg, Vec3 goal, Quat turn, Vec3 front);

Quat rotationBetween(Vec3 from, Vec3 to); // unitários

} // namespace eng
