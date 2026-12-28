#include <engine/scene_video/scene_video.h>

#include <engine/scene/components.h>
#include <engine/scene/hierarchy.h>

namespace eng {

void SceneVideo::update(World& world, Vec3 listener, double seconds) {
    ++stamp_;
    shown_.clear();
    world.each<const Video, const Transform>([&](Entity entity, const Video& video, const Transform&) {
        if (video.asset.empty()) return;
        const Vec3 place = worldTransform(world, entity).position;
        const float distance = length(place - listener);
        const auto found = playing_.find(entity.index);
        const bool same = found != playing_.end() && found->second.generation == entity.generation && found->second.loop == video.loop &&
                          found->second.player->asset() == video.asset.text();
        if (distance >= video.distance * (same ? 1.1f : 1.0f)) return; // na beirada, não fica recomeçando
        Playing& current = playing_[entity.index];
        if (!same)
            current = {entity.generation, video.loop,
                       std::make_unique<VideoPlayer>(device_, audio_, assetDir_, video.asset.text(),
                                                     VideoOptions{.loop = video.loop, .volume = video.volume, .position = place, .distance = video.distance}),
                       0};
        current.seen = stamp_;
        current.player->place(place, video.volume);
        current.player->update(seconds);
        shown_.push_back({entity, current.player.get()});
    });
    std::erase_if(playing_, [&](const auto& entry) { return entry.second.seen != stamp_; });
}

void SceneVideo::upload(rhi::CommandList& commands) {
    for (const Shown& shown : shown_) playing_.at(shown.entity.index).player->upload(commands);
}

} // namespace eng
