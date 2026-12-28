#pragma once
#include <engine/core/math.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace eng {

// Só como nasceu e há quanto tempo: o lugar em cada instante sai de travelled(), que a GPU também calcula.
// Vai para a GPU como está (mesmo layout em shaders/particles.slang).
struct Particle {
    Vec3 origin;
    float age = 0; // segundos
    Vec3 velocity;
    float life = 1;
};
static_assert(sizeof(Particle) == 32);

// Forças iguais para todas as partículas de uma fonte.
struct ParticleMotion {
    Vec3 acceleration;
    float drag = 0; // parte da velocidade perdida por segundo, como no ar

    bool operator==(const ParticleMotion&) const = default;
};
Vec3 travelled(const ParticleMotion& motion, Vec3 velocity, float age);

// Como as partículas nascem.
struct ParticleSource {
    float rate = 0;  // por segundo
    float life = 1;  // segundos, com variação de 25% para cada lado, assim como speed
    float speed = 1;
    float spread = 0; // abertura do jato em radianos, em volta do +Y da fonte; 2 pi = para todos os lados
    Vec3 area;        // tamanho da caixa de onde saem, já em unidades do mundo
};

struct Sphere {
    Vec3 center;
    float radius = 0;
};

// As partículas de uma fonte.
class Emitter {
public:
    static constexpr size_t kMaxParticles = 20'000;

    explicit Emitter(uint32_t seed = 1) : random_(seed) {}

    // Envelhece as que existem e solta as novas: as de rate, espalhadas pelo caminho da fonte desde a última
    // chamada, e burst de uma vez.
    void update(const ParticleSource& source, Vec3 position, Quat rotation, uint32_t burst, float seconds);
    void age(float seconds); // só envelhece

    std::span<const Particle> particles() const { return particles_; } // das mais velhas para as mais novas
    // Contém todas elas, com folga; size é o tamanho de cada uma.
    Sphere bounds(const ParticleMotion& motion, float size) const;

private:
    float random(); // de 0 a 1, sem o 1
    void add(const ParticleSource& source, Vec3 position, Quat rotation, float age);

    std::vector<Particle> particles_;
    uint32_t random_;
    float pending_ = 0; // fração de partícula que ainda não nasceu
    Vec3 position_;     // na última chamada
    bool placed_ = false;
};

} // namespace eng
