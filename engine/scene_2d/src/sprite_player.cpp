#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/sprite_player.h>

#include <algorithm>
#include <cmath>

namespace eng {
namespace {
constexpr float kWalking = 0.15f;  // unidades por segundo
constexpr float kInTheAir = 2;     // sem Moving, acima disto está pulando ou caindo
constexpr float kSmoothing = 0.06f; // segundos para a velocidade estimada acompanhar
} // namespace

namespace {
// Recomeça a contagem a cada volta: um número que só cresce perderia precisão.
float wrapped(float seconds, uint32_t count, float speed) {
    constexpr float kLong = 600;
    const float turn = speed > 0 ? static_cast<float>(count) / speed : 0;
    return seconds > kLong && turn > 0 && turn < kLong ? std::fmod(seconds, turn) : seconds;
}
} // namespace

uint32_t frameAt(uint32_t first, uint32_t count, float speed, bool loop, float seconds) {
    if (count <= 1 || !(speed > 0)) return first;
    const double passed = std::floor(static_cast<double>(seconds) * speed);
    if (loop) return first + static_cast<uint32_t>(std::fmod(passed, count));
    return first + static_cast<uint32_t>(std::min(passed, static_cast<double>(count - 1)));
}

void SpritePlayer::update(World& world, float seconds) {
    world.each<const Sprite>([&](Entity entity, const Sprite& sprite) {
        if (entity.index >= states_.size()) states_.resize(entity.index + 1);
        State& state = states_[entity.index];
        if (state.generation != entity.generation) state = {.generation = entity.generation};
        state.seconds += seconds;
        if (const SpriteGait* gait = world.find<SpriteGait>(entity)) {
            walk(world, entity, sprite, *gait, state, seconds);
            return;
        }
        if (!state.started || state.first != sprite.frame || state.count != sprite.frames || state.times != sprite.times) state.seconds = 0;
        state.started = true;
        state.first = sprite.frame;
        state.count = sprite.frames;
        state.times = sprite.times;
        if (sprite.loop) state.seconds = wrapped(state.seconds, state.count, sprite.speed);
    });
}

void SpritePlayer::walk(const World& world, Entity entity, const Sprite& sprite, const SpriteGait& gait, State& state, float seconds) {
    if (!world.has<Transform>(entity)) return;
    const Transform place = worldTransform(world, entity);
    if (!state.started) {
        state.position = place.position;
        state.times = gait.times; // o que já aconteceu não se repete
    } else if (seconds > 0) {
        const Vec3 now = (place.position - state.position) * (1 / seconds);
        state.velocity += (now - state.velocity) * (1 - std::exp(-seconds / kSmoothing));
        state.position = place.position;
    }

    float pace = std::hypot(state.velocity.x, state.velocity.z);
    bool grounded = std::abs(state.velocity.y) < kInTheAir;
    if (const Moving* moving = world.find<Moving>(entity)) {
        pace = moving->seated ? 0 : moving->speed;
        grounded = moving->grounded || moving->seated;
    }
    if (world.has<Moving>(entity)) state.heading = rotate(place.rotation, {0, 0, -1});
    else if (pace > kWalking) state.heading = normalize(Vec3{state.velocity.x, 0, state.velocity.z});

    uint32_t first = gait.idle, count = gait.idleFrames;
    if (!grounded && (gait.jump > 0 || gait.fall > 0)) {
        const bool falling = gait.jump == 0 || (gait.fall > 0 && state.velocity.y < 0);
        first = falling ? gait.fall : gait.jump;
        count = falling ? gait.fallFrames : gait.jumpFrames;
    } else if (pace > kWalking) {
        first = gait.walk;
        count = gait.walkFrames;
    }
    if (gait.action > 0) {
        const bool begins = gait.times != state.times;
        const bool goesOn = state.acting && sprite.speed > 0 && state.seconds * sprite.speed < static_cast<float>(gait.actionFrames);
        if (begins) state.count = 0; // recomeça, mesmo no meio da anterior
        state.acting = begins || goesOn;
        if (state.acting) {
            first = gait.action;
            count = gait.actionFrames;
        }
    }
    state.times = gait.times;
    if (!state.started || state.first != first || state.count != count) state.seconds = 0;
    state.started = true;
    state.first = first;
    state.count = count;
    if (!state.acting) state.seconds = wrapped(state.seconds, count, sprite.speed);
}

SpritePlayer::Look SpritePlayer::look(const World& world, Entity entity, const Sprite& sprite, Vec3 right, Vec3 up) const {
    const State* state = entity.index < states_.size() ? &states_[entity.index] : nullptr;
    if (!state || state->generation != entity.generation || !state->started) return {std::max(sprite.frame, 1u) - 1, sprite.flip};
    const SpriteGait* gait = world.find<SpriteGait>(entity);
    const bool loop = gait ? !state->acting : sprite.loop;
    Look result{frameAt(std::max(state->first, 1u), state->count, sprite.speed, loop, state->seconds) - 1, sprite.flip};
    if (!gait) return result;
    const float across = dot(state->heading, right);
    const float along = dot(state->heading, up);
    if (gait->fourWays) {
        const bool sideways = std::abs(across) > std::abs(along);
        result.frame += std::max(sprite.columns, 1u) * (sideways ? 2 : along > 0 ? 1 : 0);
        if (!sideways) return result;
    }
    if (across < 0) result.flip = !result.flip;
    return result;
}

} // namespace eng
