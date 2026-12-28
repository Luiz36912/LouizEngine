#pragma once
#include "workspace.h"

#include <engine/scene_edit/document.h>
#include <engine/streaming/parts.h>

#include <map>
#include <utility>
#include <vector>

namespace eng {

// Marca, no mundo do editor, o que veio de uma parte e não é um objeto da cena aberta.
struct PartContent {
    ObjectId holder = 0; // o objeto que tem o WorldPart
};

// O objeto da cena que representa a entidade: ela mesma ou, se veio de uma parte, quem a trouxe.
ObjectId ownerOf(const SceneDocument& scene, Entity entity);

// Mostra na cena aberta o que há em cada parte dela. Só para ver: muda-se no arquivo da parte.
class PartPreview {
public:
    void update(Workspace& workspace); // depois das mudanças de cada quadro

private:
    struct Shown {
        WorldPart part;
        Transform place;
        std::vector<Entity> entities;
        std::vector<std::pair<Entity, Transform>> roots; // com o lugar em relação à parte
    };
    std::map<ObjectId, Shown> shown_;
};

} // namespace eng
