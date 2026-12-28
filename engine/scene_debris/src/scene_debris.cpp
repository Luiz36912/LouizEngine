#include <engine/scene_debris/scene_debris.h>

#include "chunks.h"
#include "limp_bodies.h"
#include "surroundings.h"

#include <algorithm>

namespace eng {
namespace {
constexpr float kStep = 1.0f / 60;
constexpr float kMostSeconds = 4 * kStep; // por quadro: em um computador lento, os pedaços caem mais devagar
constexpr int kLookEvery = 6;             // passos entre buscas do que há em volta
constexpr float kPrepareEvery = 0.5f;     // segundos
} // namespace

struct SceneDebris::Impl {
    explicit Impl(Sources sources_) : sources(std::move(sources_)) {}

    // Só existe depois do primeiro tombo ou da primeira quebra.
    struct Stage {
        explicit Stage(const Sources& sources)
            : physics(bodies, PhysicsWorld::Mode::Extra,
                      [this, meshes = sources.meshes](StringId asset) { return Chunks::isShard(asset) ? chunks.shardMesh(asset) : meshes(asset); },
                      sources.terrains, sources.tiles),
              people(bodies, physics, sources.plan), chunks(bodies, physics, sources.shards), around(bodies) {}

        World bodies;
        PhysicsWorld physics;
        LimpBodies people;
        Chunks chunks;
        Surroundings around;
        float pending = 0; // segundos ainda não simulados
        int untilLook = 0;
    };

    Stage& ready() {
        if (!stage) stage = std::make_unique<Stage>(sources);
        return *stage;
    }

    Sources sources;
    std::unique_ptr<Stage> stage;
    float untilPrepare = 0;
};

SceneDebris::SceneDebris(Sources sources) : impl_(std::make_unique<Impl>(std::move(sources))) {}
SceneDebris::~SceneDebris() = default;

void SceneDebris::update(World& world, const PhysicsWorld& physics, SceneAnimation& animation, float seconds) {
    bool wanted = impl_->stage && (!impl_->stage->people.empty() || !impl_->stage->chunks.empty());
    world.each<const Ragdoll>([&](Entity, const Ragdoll&) { wanted = true; });
    world.each<const Broken>([&](Entity, const Broken&) { wanted = true; });
    bool breakable = false;
    world.each<const Breakable>([&](Entity, const Breakable&) { breakable = true; });
    if (breakable && (impl_->untilPrepare -= seconds) <= 0) {
        impl_->untilPrepare = kPrepareEvery;
        impl_->ready().chunks.prepare(world);
    }
    if (!wanted) {
        if (impl_->stage && impl_->stage->around.size() > 0) impl_->stage->around.clear();
        return;
    }

    Impl::Stage& stage = impl_->ready();
    const size_t before = stage.people.partCount() + stage.chunks.pieceCount();
    stage.people.start(world, animation);
    stage.chunks.start(world);
    if (stage.people.partCount() + stage.chunks.pieceCount() != before) stage.untilLook = 0;

    stage.pending = std::min(stage.pending + seconds, kMostSeconds);
    while (stage.pending >= kStep) {
        stage.pending -= kStep;
        if (--stage.untilLook <= 0) {
            stage.untilLook = kLookEvery;
            std::vector<Box> areas;
            stage.people.addAreas(areas);
            stage.chunks.addAreas(areas);
            if (stage.around.refresh(world, physics, areas)) { // o chão pode ter sumido
                stage.people.wake();
                stage.chunks.wake();
            }
        }
        stage.around.follow(world);
        stage.people.beforeStep();
        stage.chunks.beforeStep();
        stage.physics.step(kStep);
    }
    const float alpha = stage.pending / kStep;
    stage.people.present(world, animation, alpha, seconds);
    stage.chunks.present(alpha, seconds);
}

void SceneDebris::clear() {
    if (!impl_->stage) return;
    impl_->stage->people.clear();
    impl_->stage->chunks.clear();
    impl_->stage->around.clear();
}

std::span<const SceneDebris::Chunk> SceneDebris::chunks() const {
    return impl_->stage ? impl_->stage->chunks.shown() : std::span<const Chunk>{};
}

size_t SceneDebris::bodyCount() const { return impl_->stage ? impl_->stage->people.partCount() + impl_->stage->chunks.pieceCount() : 0; }
size_t SceneDebris::activeCount() const { return impl_->stage ? impl_->stage->physics.activeCount() : 0; }

} // namespace eng
