#include <engine/assets/rig.h>

#include <algorithm>

namespace eng {

int Rig::findNode(StringId name) const {
    const auto found = std::ranges::find(nodes, name, &RigNode::name);
    return found == nodes.end() ? -1 : static_cast<int>(found - nodes.begin());
}

int Rig::findClip(StringId name) const {
    const auto found = std::ranges::find(clips, name, &Clip::name);
    return found == clips.end() ? -1 : static_cast<int>(found - clips.begin());
}

int Rig::findShape(StringId name) const {
    const auto found = std::ranges::find(shapes, name, &Shape::name);
    return found == shapes.end() ? -1 : static_cast<int>(found - shapes.begin());
}

void placeNodes(const Rig& rig, std::span<const NodePose> poses, std::span<Mat3x4> nodes) {
    for (size_t i = 0; i < rig.nodes.size(); ++i) {
        const Mat3x4 local = composeAffine(poses[i].position, poses[i].rotation, poses[i].scale);
        const int parent = rig.nodes[i].parent;
        nodes[i] = parent < 0 ? local : nodes[static_cast<size_t>(parent)] * local;
    }
}

void placeBones(const Rig& rig, std::span<const Mat3x4> nodes, std::span<Mat3x4> bones) {
    for (size_t i = 0; i < rig.bones.size(); ++i) bones[i] = nodes[rig.bones[i].node] * rig.bones[i].inverseBind;
}

std::vector<Mat3x4> restBones(const Rig& rig) {
    std::vector<NodePose> poses;
    for (const RigNode& node : rig.nodes) poses.push_back(node.rest);
    std::vector<Mat3x4> nodes(rig.nodes.size());
    std::vector<Mat3x4> bones(rig.bones.size());
    placeNodes(rig, poses, nodes);
    placeBones(rig, nodes, bones);
    return bones;
}

} // namespace eng
