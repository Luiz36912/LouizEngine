#pragma once
#include <engine/physics/character.h>
#include <engine/physics/physics_world.h>
#include <engine/renderer/renderer.h>
#include <engine/scene_navigation/walkers.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace eng {

// Mostra por onde um personagem consegue andar, em volta de um ponto, e acompanha as mudanças da cena. Portas,
// elevadores e o que mais se mexe ficam de fora: só contam com o jogo rodando.
class WalkOverlay {
public:
    // world deve viver mais que este objeto.
    WalkOverlay(World& world, PhysicsWorld::MeshSource meshes, TerrainSource terrains, TilesSource tiles);

    // Caixas finas sobre o chão, para SceneRenderer::render(). Aparecem aos poucos.
    std::span<const Instance> update(const Character& character, Vec3 center);

private:
    void rebuild();
    void add(const WalkMap::Region& region, float x0, float z0, float x1, float z1, float height);

    PhysicsWorld physics_;
    std::optional<WalkMap> map_;
    int32_t tileX_ = 0;
    int32_t tileZ_ = 0;
    bool pending_ = true;
    std::vector<Instance> shown_;
};

} // namespace eng
