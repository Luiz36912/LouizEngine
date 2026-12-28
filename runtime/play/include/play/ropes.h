#pragma once
#include <engine/ecs/world.h>
#include <engine/renderer/renderer.h>

#include <vector>

namespace eng {

// As cordas da cena (Joint do tipo "rope") como blocos finos, para SceneRenderer::render(). Frouxas, fazem uma barriga.
std::vector<Instance> ropes(World& world);

} // namespace eng
