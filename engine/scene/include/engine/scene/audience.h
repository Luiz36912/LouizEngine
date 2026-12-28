#pragma once
#include <engine/ecs/world.h>

#include <vector>

namespace eng {

// Só estas pessoas veem a entidade e esbarram nela; sem este componente, todas. O que está dentro dela, ou preso a ela, vai
// junto. Existe só no servidor: não vai para arquivo nem rede.
struct Audience {
    std::vector<Entity> people;
    bool part = false; // a entidade tem uma parte do mundo: vale para o que há na parte, e não para a própria entidade

    bool has(Entity person) const;
};

// Uma pessoa sempre vê a si mesma.
bool seenBy(const World& world, Entity entity, Entity person);
bool limited(const World& world, Entity entity); // há quem não a veja

} // namespace eng
