#include <engine/navigation/avoidance.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace eng {
namespace {

constexpr float kHorizon = 2; // segundos de antecedência
constexpr float kGap = 0.1f;  // folga entre os dois

// Quando os dois se tocam, com esta velocidade relativa; kHorizon se não se tocarem antes.
float timeToTouch(Vec3 path, Vec3 velocity, float reach) {
    const float px = path.x, pz = path.z, vx = velocity.x, vz = velocity.z;
    const float distance = px * px + pz * pz - reach * reach;
    const float closing = px * vx + pz * vz;
    if (closing <= 0) return kHorizon; // estão se afastando
    if (distance <= 0) return 0;
    const float speed = vx * vx + vz * vz;
    const float inside = closing * closing - speed * distance;
    if (inside < 0) return kHorizon;
    return std::min((closing - std::sqrt(inside)) / speed, kHorizon);
}

} // namespace

Vec3 avoid(Vec3 position, Vec3 velocity, float radius, Vec3 wanted, std::span<const Neighbour> others,
           const std::function<bool(Vec3)>& free) {
    const float speed = std::hypot(wanted.x, wanted.z);
    if (speed < 0.01f || others.empty()) return wanted;

    const auto risk = [&](Vec3 candidate) {
        float soonest = kHorizon;
        for (const Neighbour& other : others) {
            const Vec3 path = other.position - position;
            // Se o outro também desvia, basta fazer metade: o que se muda conta em dobro.
            const Vec3 mine = other.yields ? candidate * 2 - velocity : candidate;
            soonest = std::min(soonest, timeToTouch({path.x, 0, path.z}, {mine.x - other.velocity.x, 0, mine.z - other.velocity.z},
                                                    radius + other.radius + kGap));
        }
        return soonest;
    };
    const float straight = risk(wanted);
    if (straight >= kHorizon) return wanted;

    // Todos preferem a direita: dois que se encontram de frente não vão para o mesmo lado.
    struct Turn {
        float degrees = 0;
        float bias = 0;
    };
    constexpr std::array<Turn, 11> kTurns{{{0, 0}, {-15, 0}, {15, 0.05f}, {-30, 0}, {30, 0.05f}, {-50, 0},
                                           {50, 0.05f}, {-75, 0}, {75, 0.05f}, {-105, 0}, {105, 0.05f}}};
    Vec3 best = {};
    float bestScore = std::numeric_limits<float>::max();
    for (const float pace : {1.0f, 0.5f})
        for (const auto& [degrees, bias] : kTurns) {
            const Vec3 candidate = rotate(axisAngle({0, 1, 0}, radians(degrees)), wanted) * pace;
            const float soon = risk(candidate);
            const float change = std::hypot(candidate.x - wanted.x, candidate.z - wanted.z) / speed;
            const float swing = std::hypot(candidate.x - velocity.x, candidate.z - velocity.z) / speed;
            const float score = change + bias + swing * 0.25f + (kHorizon - soon) / (soon + 0.15f) * 0.5f;
            if (score >= bestScore) continue;
            if (degrees != 0 && free && !free(position + candidate * std::max(0.4f, radius / speed))) continue;
            bestScore = score;
            best = candidate;
        }
    // Parar só se andar em qualquer direção for bater já.
    const float still = 1.2f + (kHorizon - risk({})) / (risk({}) + 0.15f) * 0.5f;
    return bestScore <= still ? best : Vec3{};
}

} // namespace eng
