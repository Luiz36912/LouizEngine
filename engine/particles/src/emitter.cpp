#include <engine/particles/emitter.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eng {
namespace {
constexpr float kFastest = 150;      // m/s; acima disto a fonte foi mudada de lugar, não andou
constexpr float kShortestLife = 0.01f;
} // namespace

Vec3 travelled(const ParticleMotion& motion, Vec3 velocity, float age) {
    // Quanto resta do caminho que a velocidade e a força fariam sem atrito: 1 e 1/2 quando ele é zero.
    const float s = motion.drag * age;
    const bool little = s < 0.1f; // aqui a divisão perderia precisão; a série não
    const float coasting = little ? 1 - s / 2 + s * s / 6 - s * s * s / 24 : (1 - std::exp(-s)) / s;
    const float pushed = little ? 0.5f - s / 6 + s * s / 24 - s * s * s / 120 : (1 - coasting) / s;
    return velocity * (age * coasting) + motion.acceleration * (age * age * pushed);
}

float Emitter::random() { // xorshift: igual em qualquer compilador
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ >> 8) / 16777216.0f;
}

void Emitter::age(float seconds) {
    for (Particle& particle : particles_) particle.age += seconds;
    std::erase_if(particles_, [](const Particle& particle) { return particle.age >= particle.life; });
}

void Emitter::update(const ParticleSource& source, Vec3 position, Quat rotation, uint32_t burst, float seconds) {
    age(seconds);
    if (!placed_ || length(position - position_) > kFastest * std::max(seconds, 0.001f)) position_ = position;
    placed_ = true;

    pending_ += std::max(source.rate, 0.0f) * seconds;
    const auto room = [&] { return kMaxParticles - particles_.size(); };
    const auto born = static_cast<size_t>(std::min(pending_, static_cast<float>(kMaxParticles)));
    pending_ = std::min(pending_ - static_cast<float>(born), 1.0f);
    const size_t count = std::min(born, room());
    for (size_t i = 0; i < count; ++i) {
        const float since = (static_cast<float>(count - i) - random()) / static_cast<float>(count); // 0 = agora
        add(source, blend(position, position_, since), rotation, since * seconds);
    }
    const size_t together = std::min<size_t>(burst, room());
    for (size_t i = 0; i < together; ++i) add(source, position, rotation, 0);
    position_ = position;
}

void Emitter::add(const ParticleSource& source, Vec3 position, Quat rotation, float age) {
    const auto vary = [&](float value) { return value * (0.75f + 0.5f * random()); };
    const float life = std::max(vary(source.life), kShortestLife);
    if (age >= life) return;
    // Direções espalhadas por igual dentro do cone.
    const float narrowest = std::cos(std::clamp(source.spread * 0.5f, 0.0f, std::numbers::pi_v<float>));
    const float up = narrowest + (1 - narrowest) * random();
    const float side = std::sqrt(std::max(1 - up * up, 0.0f));
    const float turn = 2 * std::numbers::pi_v<float> * random();
    const Vec3 direction{side * std::cos(turn), up, side * std::sin(turn)};
    const float x = random() - 0.5f, y = random() - 0.5f, z = random() - 0.5f;
    const Vec3 place = source.area * Vec3{x, y, z};
    const float speed = vary(source.speed);
    particles_.push_back({position + rotate(rotation, place), age, rotate(rotation, direction) * speed, life});
}

Sphere Emitter::bounds(const ParticleMotion& motion, float size) const {
    if (particles_.empty()) return {position_, 0};
    Vec3 low = particles_.front().origin;
    Vec3 high = low;
    float fastest = 0;
    float oldest = 0;
    for (const Particle& particle : particles_) {
        const Vec3 p = particle.origin;
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        fastest = std::max(fastest, dot(particle.velocity, particle.velocity));
        oldest = std::max(oldest, particle.age);
    }
    // O atrito só encurta o caminho.
    const float reach = std::sqrt(fastest) * oldest + 0.5f * length(motion.acceleration) * oldest * oldest;
    return {(low + high) * 0.5f, length(high - low) * 0.5f + reach + size};
}

} // namespace eng
