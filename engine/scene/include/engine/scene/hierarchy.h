#pragma once
#include <engine/scene/components.h>

#include <span>
#include <vector>

namespace eng {

// Aplica o transform do pai ao do filho. Um pai girado e com escala desigual não
// inclina o filho; a escala é multiplicada eixo a eixo.
Transform combine(const Transform& parent, const Transform& child);

// Inversa de combine(): o filho que, dentro de parent, fica em world. Onde a escala do
// pai é zero, não há resposta e o resultado é zero.
Transform relativeTo(const Transform& parent, const Transform& world);

// Posição final da entidade, somando todos os pais.
Transform worldTransform(const World& world, Entity entity);

// Lugar do modelo de uma entidade que está em place.
Transform modelTransform(const Transform& place, const Model& model);

// Entidade inválida solta do pai. Lança std::logic_error se formar um ciclo.
void setParent(World& world, Entity child, Entity parent);

// A entidade e todos os descendentes; cada pai antes dos filhos.
std::vector<Entity> treeOf(World& world, Entity root);

// Destrói a entidade e todos os descendentes.
void destroyTree(World& world, Entity root);
void destroyTrees(World& world, std::span<const Entity> roots); // o mesmo com muitas, bem mais depressa que uma a uma

} // namespace eng
