#include <engine/scene_particles/scene_particles.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace eng {

void SceneParticles::update(World& world, float seconds, const Places& place) {
    if (std::exchange(world_, &world) != &world) states_.clear();
    for (auto& [id, state] : states_) state.used = false;
    world.each<const Particles>([&](Entity entity, const Particles& settings) {
        const uint64_t id = uint64_t{entity.generation} << 32 | entity.index;
        const auto [found, created] = states_.try_emplace(id, State{Emitter(entity.index * 2654435761u + 1), {}, 0, false});
        State& state = found->second;
        state.used = true;
        state.settings = settings;
        const uint32_t burst = settings.times > state.times ? settings.burst : 0;
        state.times = settings.times;
        const Transform at = place(entity);
        const Vec3 size{std::abs(at.scale.x), std::abs(at.scale.y), std::abs(at.scale.z)};
        state.emitter.update({.rate = settings.rate,
                              .life = settings.life,
                              .speed = settings.speed,
                              .spread = radians(std::clamp(settings.spread, 0.0f, 360.0f)),
                              .area = settings.area * size},
                             at.position, at.rotation, burst, seconds);
    });
    for (auto& [id, state] : states_)
        if (!state.used) state.emitter.age(seconds);
    std::erase_if(states_, [](const auto& item) { return !item.second.used && item.second.emitter.particles().empty(); });
    clouds_.clear();
    for (const auto& [id, state] : states_) {
        if (state.emitter.particles().empty()) continue;
        const Particles& look = state.settings;
        const ParticleMotion motion{{0, -look.gravity, 0}, std::max(look.drag, 0.0f)};
        clouds_.push_back({look, motion, state.emitter.particles(),
                           state.emitter.bounds(motion, std::max(std::abs(look.size), std::abs(look.endSize)))});
    }
}

} // namespace eng
