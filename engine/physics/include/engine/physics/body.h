#pragma once
#include <engine/scene/components.h>
#include <engine/scene/registry.h>

#include <cstdint>

namespace eng {

// Dá colisão a uma entidade.
struct Body {
    // "static": não se move sozinho (chão, paredes).
    // "dynamic": cai, é empurrado e tomba. Não pode ter pai.
    // "kinematic": segue o Transform e empurra os outros (elevador, porta).
    StringId motion{"static"};

    // "box", "sphere", "cylinder", "capsule", ou "model" para usar a malha do Model. "terrain": o relevo do Terrain.
    // "tiles": os blocos do Tiles da mesma entidade; size não vale.
    // "plants": um cilindro do tamanho size, vezes o de cada planta, no pé de cada uma das Plants.
    StringId shape{"box"};
    Vec3 size{1, 1, 1}; // multiplicado pela escala do Transform; formas redondas usam x (diâmetro) e y (altura)
    Vec3 offset;        // centro da forma em relação ao Transform

    float mass = 0; // kg; 0 = calcula pelo volume
    float friction = 0.5f;
    float bounce = 0; // 0 não quica, 1 quica sem perder altura
    bool trigger = false; // só detecta contato, sem barrar
    StringId hitSound;    // som ao bater, da pasta assets
    bool flat = false;    // jogo 2D: só se move em X e Y e só gira em torno de Z
    StringId mesh; // forma "model": outra malha, só para a colisão, em vez da do Model. Assim o que se vê pode ser detalhado, e o que barra, liso

    // O que ele barra. "all": tudo. "bodies": quem anda e os outros corpos; tiros e câmera passam. "rays": só os raios, como tiros e
    // câmera. Os dois últimos são para corpos "static".
    StringId stops{"all"};

    template <class V>
    void fields(V& v) {
        v("motion", motion);
        v("shape", shape);
        v("size", size);
        v("offset", offset);
        v("mass", mass);
        v("friction", friction);
        v("bounce", bounce);
        v("trigger", trigger);
        v("hitSound", hitSound);
        v("flat", flat);
        v("mesh", mesh);
        v("stops", stops);
    }
    bool operator==(const Body&) const = default;
};

// Corpos da mesma família não barram uns aos outros, como as partes de um boneco. Só neste computador.
struct Family {
    uint32_t id = 0;
};

struct Character;
// Para os outros esbarrarem em um personagem que não tem Body.
Body bodyFor(const Character& character, Vec3 scale);

// Body, Character, Joint, Vehicle, Wheel e Driving.
void registerPhysicsComponents(Registry& registry);

} // namespace eng
