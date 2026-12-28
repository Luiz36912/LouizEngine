#include <engine/animation/pose.h>

#include <algorithm>
#include <cstddef>

namespace eng {
namespace {

struct Between {
    size_t first = 0;
    size_t second = 0;
    float amount = 0;
};

// As chaves costumam ter o mesmo intervalo: o palpite quase sempre acerta de primeira.
Between findKeys(const ClipTrack& track, float seconds) {
    const std::vector<float>& times = track.times;
    const size_t last = times.size() - 1;
    if (last == 0 || seconds <= times[0]) return {0, 0, 0};
    if (seconds >= times[last]) return {last, last, 0};
    const float guess = (seconds - times[0]) / (times[last] - times[0]) * static_cast<float>(last);
    size_t key = std::min(static_cast<size_t>(guess), last - 1);
    while (times[key] > seconds) --key;
    while (times[key + 1] <= seconds) ++key;
    if (track.step) return {key, key, 0};
    return {key, key + 1, (seconds - times[key]) / (times[key + 1] - times[key])};
}

Vec3 mix(const Vec4& a, const Vec4& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

} // namespace

void restPose(const Rig& rig, Pose& pose) {
    pose.resize(rig.nodes.size());
    for (size_t i = 0; i < pose.size(); ++i) pose[i] = rig.nodes[i].rest;
}

void sampleClip(const Rig& rig, const Clip& clip, float seconds, Pose& pose) {
    restPose(rig, pose);
    for (const ClipTrack& track : clip.tracks) {
        const Between keys = findKeys(track, seconds);
        const Vec4& a = track.values[keys.first];
        const Vec4& b = track.values[keys.second];
        NodePose& node = pose[track.node];
        switch (track.target) {
        case ClipTrack::Target::Position: node.position = mix(a, b, keys.amount); break;
        case ClipTrack::Target::Scale: node.scale = mix(a, b, keys.amount); break;
        case ClipTrack::Target::Rotation:
            node.rotation = normalize(Quat{a.x + (b.x - a.x) * keys.amount, a.y + (b.y - a.y) * keys.amount,
                                           a.z + (b.z - a.z) * keys.amount, a.w + (b.w - a.w) * keys.amount});
            break;
        }
    }
}

void blendPose(const Rig& rig, Pose& pose, const Pose& other, float amount, int part) {
    if (amount <= 0) return;
    static thread_local std::vector<bool> inside;
    if (part >= 0) inside.assign(pose.size(), false);
    for (size_t i = 0; i < pose.size(); ++i) {
        if (part >= 0) { // os pais vêm antes na lista
            const int parent = rig.nodes[i].parent;
            inside[i] = static_cast<int>(i) == part || (parent >= 0 && inside[static_cast<size_t>(parent)]);
            if (!inside[i]) continue;
        }
        pose[i].position = blend(pose[i].position, other[i].position, amount);
        pose[i].rotation = blend(pose[i].rotation, other[i].rotation, amount);
        pose[i].scale = blend(pose[i].scale, other[i].scale, amount);
    }
}

} // namespace eng
