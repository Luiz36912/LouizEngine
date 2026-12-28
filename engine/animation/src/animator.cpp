#include <engine/animation/animator.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>

namespace eng {
namespace {

constexpr float kGaitBlend = 0.15f;  // segundos, entre chão e ar
constexpr float kFallDelay = 0.08f;  // um degrau não conta como queda
constexpr float kPaceRate = 12;      // por segundo; suaviza mudanças de velocidade
constexpr float kActionIn = 0.08f;
constexpr float kActionOut = 0.18f;
constexpr size_t kMaxLayers = 4;

const Clip& clipAt(const Rig& rig, int index) { return rig.clips[static_cast<size_t>(index)]; }

float wrap(float time, float length) {
    if (!(length > 0)) return 0;
    const float rest = std::fmod(time, length);
    return rest < 0 ? rest + length : rest;
}

float smooth(float t) { return t * t * (3 - 2 * t); }

} // namespace

void Animator::update(const Rig& rig, const AnimatorInput& input, float seconds) {
    fallTime_ = input.grounded ? 0 : fallTime_ + seconds;
    const bool falling = input.air >= 0 && fallTime_ > kFallDelay;
    const int what = input.clip >= 0 ? input.clip : !input.walks ? kRest : falling ? input.air : kGround;
    const bool chosen = input.clip >= 0;
    const float first = !chosen ? 0 : input.speed < 0 ? clipAt(rig, what).seconds - input.start : input.start;

    if (layers_.empty()) layers_.push_back({what, first, chosen && input.loop, 1, 0});
    else if (layers_.back().what != what || (chosen && input.again != again_)) {
        layers_.push_back({what, first, chosen && input.loop, 0, chosen || !input.walks ? input.blend : kGaitBlend});
        if (layers_.size() > kMaxLayers) layers_.erase(layers_.begin());
        layers_.front().shown = 1;
    }
    if (chosen) layers_.back().loop = input.loop;
    again_ = input.again;

    for (Layer& layer : layers_) {
        if (layer.shown < 1) layer.shown = layer.blend > 0 ? std::min(layer.shown + seconds / layer.blend, 1.0f) : 1;
        if (layer.what < 0) continue;
        const float length = clipAt(rig, layer.what).seconds;
        layer.time += seconds * (chosen && &layer == &layers_.back() ? input.speed : 1);
        layer.time = layer.loop ? wrap(layer.time, length) : std::clamp(layer.time, 0.0f, length);
    }
    // O que já foi coberto por completo não precisa mais ser calculado.
    const auto covering = std::find_if(layers_.rbegin(), layers_.rend(), [](const Layer& layer) { return layer.shown >= 1; });
    if (covering != layers_.rend()) layers_.erase(layers_.begin(), std::prev(covering.base()));
    if (input.walks) updateGround(rig, input, seconds);

    if (input.times != times_ && started_ && input.action >= 0) action_ = {input.action, input.part, 0};
    else if (action_.clip >= 0) {
        action_.time += seconds;
        if (action_.time >= clipAt(rig, action_.clip).seconds) action_ = {};
    }
    times_ = input.times;
    started_ = true;
}

void Animator::updateGround(const Rig& rig, const AnimatorInput& input, float seconds) {
    idle_ = input.idle;
    walk_ = input.walk >= 0 ? input.walk : input.run;
    run_ = input.run >= 0 ? input.run : input.walk;
    idleTime_ += seconds;
    pace_ = started_ ? pace_ + (input.pace - pace_) * (1 - std::exp(-kPaceRate * seconds)) : input.pace;
    if (walk_ < 0) {
        going_ = 0;
        return;
    }
    const float walkSpeed = std::max(input.walkSpeed, 0.01f);
    const float runSpeed = std::max(input.runSpeed, walkSpeed + 0.01f);
    going_ = std::clamp(pace_ / walkSpeed, 0.0f, 1.0f);
    running_ = std::clamp((pace_ - walkSpeed) / (runSpeed - walkSpeed), 0.0f, 1.0f);
    // Passos por segundo: os de cada animação, misturados. Acima da corrida, acelera.
    const auto cycles = [&](int clip) { return 1 / std::max(clipAt(rig, clip).seconds, 0.05f); };
    const float rate = cycles(walk_) + (cycles(run_) - cycles(walk_)) * running_;
    step_ = wrap(step_ + seconds * rate * std::max(pace_ / runSpeed, 1.0f), 1);
}

void Animator::sampleGround(const Rig& rig, Pose& pose) const {
    static thread_local Pose other;
    if (going_ < 0.999f) {
        if (idle_ >= 0) sampleClip(rig, clipAt(rig, idle_), wrap(idleTime_, clipAt(rig, idle_).seconds), pose);
        else restPose(rig, pose);
    }
    if (going_ <= 0.001f) return;
    static thread_local Pose steps;
    const auto at = [&](int clip) { return step_ * clipAt(rig, clip).seconds; };
    Pose& moving = going_ < 0.999f ? steps : pose;
    if (running_ > 0.999f) {
        sampleClip(rig, clipAt(rig, run_), at(run_), moving);
    } else {
        sampleClip(rig, clipAt(rig, walk_), at(walk_), moving);
        if (running_ > 0.001f && run_ != walk_) {
            sampleClip(rig, clipAt(rig, run_), at(run_), other);
            blendPose(rig, moving, other, running_);
        }
    }
    if (going_ < 0.999f) blendPose(rig, pose, steps, going_);
}

void Animator::sampleLayer(const Rig& rig, const Layer& layer, Pose& pose) const {
    if (layer.what == kGround) sampleGround(rig, pose);
    else if (layer.what == kRest) restPose(rig, pose);
    else sampleClip(rig, clipAt(rig, layer.what), layer.time, pose);
}

void Animator::evaluate(const Rig& rig, std::vector<Mat3x4>& nodes) const {
    static thread_local Pose pose;
    static thread_local Pose other;
    if (layers_.empty()) restPose(rig, pose);
    for (size_t i = 0; i < layers_.size(); ++i) {
        sampleLayer(rig, layers_[i], i == 0 ? pose : other);
        if (i > 0) blendPose(rig, pose, other, smooth(layers_[i].shown));
    }
    if (action_.clip >= 0) {
        const Clip& clip = clipAt(rig, action_.clip);
        sampleClip(rig, clip, action_.time, other);
        const float amount = std::min({action_.time / kActionIn, (clip.seconds - action_.time) / kActionOut, 1.0f});
        blendPose(rig, pose, other, smooth(std::clamp(amount, 0.0f, 1.0f)), action_.part);
    }
    nodes.resize(rig.nodes.size());
    placeNodes(rig, pose, nodes);
}

} // namespace eng
