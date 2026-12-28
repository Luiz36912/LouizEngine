#pragma once
#include <engine/assets/rig.h>

#include <span>
#include <vector>

namespace eng {

using Pose = std::vector<NodePose>; // uma por RigNode

void restPose(const Rig& rig, Pose& pose);
// Partes que a animação não move ficam em repouso.
void sampleClip(const Rig& rig, const Clip& clip, float seconds, Pose& pose);
// 0 mantém pose; 1 troca por other. Com part, só muda aquele nó e os que dependem dele.
void blendPose(const Rig& rig, Pose& pose, const Pose& other, float amount, int part = -1);

} // namespace eng
