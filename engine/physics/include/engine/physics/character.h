#pragma once
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>
#include <engine/scene/components.h>

#include <cstdint>

namespace eng {

inline constexpr float kStepHeight = 0.55f; // degrau que o personagem sobe sem pular
inline constexpr float kStepDepth = 0.08f;  // o fundo que ele precisa ter: a moldura de uma parede não é degrau
inline constexpr float kMaxSlope = 50;      // graus; em rampas mais íngremes ele escorrega

// Quem anda: um jogador, ou qualquer entidade que os scripts mandem andar. O Transform fica no meio dele.
// Vai pela rede: o cliente precisa dos valores para prever o próprio movimento.
struct Character {
    float speed = 10; // unidades por segundo
    float jumpSpeed = 10;
    float radius = 0.5f;
    float height = 2;
    float turnSpeed = 900; // graus por segundo até olhar para onde anda; 0 = na hora. Com speed 0, não vira: quem gira são os scripts
    StringId jumpSound; // da pasta assets
    StringId landSound;
    bool flat = false; // jogo 2D visto de lado: só anda em X, sem sair do Z em que está, e atravessa os outros personagens
    bool ghost = false; // atravessa os outros personagens, e eles a ele
    bool steer = false; // os lados do direcional giram a pessoa, e para a frente ela anda aonde olha: não depende da câmera

    template <class V>
    void fields(V& v) {
        v("speed", speed);
        v("jumpSpeed", jumpSpeed);
        v("radius", radius);
        v("height", height);
        v("turnSpeed", turnSpeed);
        v("jumpSound", jumpSound);
        v("landSound", landSound);
        v("flat", flat);
        v("ghost", ghost);
        v("steer", steer);
    }
};

// Plataforma sob os pés: um corpo "kinematic", que leva o personagem junto.
struct Ride {
    Entity platform; // inválida se não houver
    Transform place; // global, onde ela estava quando a posição do personagem foi calculada
};

// O que o personagem guarda entre passos, além do Transform.
struct Motion {
    Vec3 velocity; // em uma plataforma, y é em relação a ela
    bool grounded = false;
    Ride ride;
};

// Comandos da pessoa, só no servidor. Os bits seguem a ordem das ações em input.json.
struct Controls {
    Vec3 move;           // direção no chão, comprimento até 1
    Vec3 look{0, 0, -1}; // para onde a câmera aponta
    Vec3 eye;                // onde a câmera está
    Vec3 pointer{0, 0, -1};  // direção do mouse na cena; o centro da tela se ele estiver preso
    uint32_t down = 0;
    uint32_t pressed = 0; // apertados desde o passo anterior
    bool loading = false; // o aparelho da pessoa ainda lê modelos ou imagens que já deviam aparecer
};

} // namespace eng
