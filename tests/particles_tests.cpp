#include "check.h"

#include <engine/scene_particles/scene_particles.h>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace eng;

namespace {

// A fórmula fechada deve dar o mesmo que somar passo a passo.
void motionMatchesSteps() {
    for (const ParticleMotion& motion : {ParticleMotion{{0, -9.8f, 0}, 0}, ParticleMotion{{1, 2, -3}, 0.7f}, ParticleMotion{{0, 0, 0}, 5}}) {
        const Vec3 start{3, 8, -2};
        double x = 0, y = 0, vx = start.x, vy = start.y;
        constexpr int kSteps = 200'000;
        constexpr double kStep = 2.0 / kSteps;
        for (int i = 0; i < kSteps; ++i) {
            vx += (motion.acceleration.x - motion.drag * vx) * kStep;
            vy += (motion.acceleration.y - motion.drag * vy) * kStep;
            x += vx * kStep;
            y += vy * kStep;
        }
        const Vec3 found = travelled(motion, start, 2);
        CHECK(std::abs(found.x - x) < 0.01 && std::abs(found.y - y) < 0.01);
    }
    // Sem salto onde a conta muda por causa do atrito pequeno.
    const Vec3 without = travelled({{0, -9.8f, 0}, 0.0009f}, {5, 5, 5}, 3);
    const Vec3 with = travelled({{0, -9.8f, 0}, 0.0011f}, {5, 5, 5}, 3);
    CHECK(length(without - with) < 0.15f);
}

void emitterKeepsTheRate() {
    const ParticleSource source{.rate = 200, .life = 1, .speed = 3, .spread = radians(40)};
    for (const float step : {1 / 30.0f, 1 / 144.0f, 1 / 2000.0f}) { // o mesmo em qualquer FPS
        Emitter emitter;
        for (float time = 0; time < 4; time += step) emitter.update(source, {}, {}, 0, step);
        CHECK(emitter.particles().size() > 180 && emitter.particles().size() < 220);
        for (const Particle& particle : emitter.particles()) {
            CHECK(particle.age >= 0 && particle.age < particle.life && particle.life >= 0.75f && particle.life <= 1.25f);
            const float speed = length(particle.velocity);
            CHECK(speed > 2.24f && speed < 3.76f && particle.velocity.y / speed > std::cos(radians(20.1f)));
        }
        CHECK(std::ranges::is_sorted(emitter.particles(), [](const Particle& a, const Particle& b) { return a.age > b.age + 1e-3f; }));
        for (float time = 0; time < 1.3f; time += step) emitter.age(step);
        CHECK(emitter.particles().empty());
    }
}

void emitterDirections() {
    Emitter emitter;
    emitter.update({.life = 10, .speed = 1, .spread = 2 * std::numbers::pi_v<float>}, {}, {}, 4000, 0.01f);
    Vec3 sum;
    for (const Particle& particle : emitter.particles()) sum = sum + normalize(particle.velocity);
    CHECK(emitter.particles().size() == 4000 && length(sum) < 200); // por igual para todos os lados

    // A fonte virada de lado solta para o lado, e a caixa vira junto.
    Emitter turned;
    turned.update({.life = 10, .speed = 1, .area = {0, 6, 0}}, {5, 0, 0}, axisAngle({0, 0, 1}, radians(-90)), 500, 0.01f);
    for (const Particle& particle : turned.particles()) {
        CHECK(particle.velocity.x > 0.7f && std::abs(particle.velocity.y) < 1e-4f);
        CHECK(std::abs(particle.origin.x - 5) <= 3.001f && std::abs(particle.origin.y) < 1e-4f);
    }
}

void movingEmitter() {
    const ParticleSource source{.rate = 1000, .life = 10};
    Emitter emitter;
    emitter.update(source, {}, {}, 0, 0);
    emitter.update(source, {10, 0, 0}, {}, 0, 0.1f); // 100 m/s: espalhadas pelo caminho
    int early = 0;
    for (const Particle& particle : emitter.particles()) early += particle.origin.x < 5;
    CHECK(emitter.particles().size() == 100 && early > 40 && early < 60);

    Emitter jumped; // mudou de lugar: nada no meio do caminho
    jumped.update(source, {}, {}, 0, 0);
    jumped.update(source, {500, 0, 0}, {}, 0, 0.1f);
    for (const Particle& particle : jumped.particles()) CHECK(particle.origin.x == 500);
}

void limits() {
    Emitter emitter;
    emitter.update({.rate = 1e9f, .life = 100}, {}, {}, 1'000'000, 10);
    CHECK(emitter.particles().size() == Emitter::kMaxParticles);
    emitter.update({.rate = -5, .life = -1, .speed = 0, .spread = 0}, {}, {}, 3, 0.01f);
    CHECK(emitter.particles().size() == Emitter::kMaxParticles);

    const ParticleMotion motion{{0, -20, 0}, 0.5f};
    Emitter fountain;
    for (int i = 0; i < 200; ++i)
        fountain.update({.rate = 300, .life = 3, .speed = 12, .spread = 3, .area = {4, 1, 2}}, {7, 1, 0}, {}, 0, 0.02f);
    const Sphere sphere = fountain.bounds(motion, 0.4f);
    for (const Particle& particle : fountain.particles())
        CHECK(length(particle.origin + travelled(motion, particle.velocity, particle.age) - sphere.center) + 0.4f <= sphere.radius + 1e-3f);
}

void entities() {
    World world;
    SceneParticles particles;
    const auto place = [&](Entity entity) { return world.get<Transform>(entity); };
    const auto run = [&](World& in, float seconds) {
        for (float time = 0; time < seconds; time += 0.02f) particles.update(in, 0.02f, place);
    };
    const auto count = [&] {
        size_t total = 0;
        for (const SceneParticles::Cloud& cloud : particles.clouds()) total += cloud.particles.size();
        return total;
    };
    const Entity source = world.create();
    world.add<Transform>(source, {.position = {0, 4, 0}});
    world.add<Particles>(source, {.rate = 0, .life = 1, .burst = 25});
    run(world, 0.1f);
    CHECK(particles.clouds().empty());
    ++world.get<Particles>(source).times;
    run(world, 0.1f);
    CHECK(count() == 25 && particles.clouds().front().bounds.center.y == 4); // uma vez só
    ++world.get<Particles>(source).times;
    run(world, 0.1f);
    CHECK(count() == 50);
    world.get<Particles>(source).times = 0; // diminuir não solta
    run(world, 0.1f);
    CHECK(count() == 50);

    // O que já saiu continua depois que a entidade some.
    world.destroy(source);
    run(world, 0.1f);
    CHECK(count() == 50);
    run(world, 1.5f);
    CHECK(particles.clouds().empty());

    // Criada já com um jato, como um efeito que um script põe em um lugar.
    const Entity effect = world.create();
    world.add<Transform>(effect, {});
    world.add<Particles>(effect, {.rate = 0, .life = 5, .burst = 10, .times = 1});
    run(world, 0.1f);
    CHECK(count() == 10);

    World other; // trocar de cena não leva nada junto
    run(other, 0.1f);
    CHECK(particles.clouds().empty());
}

} // namespace

int main() {
    motionMatchesSteps();
    emitterKeepsTheRate();
    emitterDirections();
    movingEmitter();
    limits();
    entities();
    return testResult();
}
