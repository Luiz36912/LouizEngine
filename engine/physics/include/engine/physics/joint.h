#pragma once
#include <engine/core/color.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>

#include <cstdint>

namespace eng {

// Liga um corpo "dynamic" a outro corpo ou a um lugar fixo: dobradiça, trilho, corda. A posição em que os dois
// estão quando a junta surge é o zero dela. Em uma entidade sem Body vale para o corpo em que ela está; assim um
// corpo tem várias juntas, uma em cada filho.
struct Joint {
    // "hinge": gira em torno de axis (porta, gangorra).
    // "slider": desliza ao longo de axis (gaveta, portão).
    // "ball": gira para todos os lados em torno do ponto (corrente, reboque). Com max, axis só se inclina até ali e
    // só torce até twist, como um ombro.
    // "rope": os dois pontos ficam a no máximo max de distância.
    // "fixed": não se movem um em relação ao outro.
    StringId type{"hinge"};
    StringId other;      // nome da entidade; vazio = parado na cena. Com vários iguais, o mais próximo
    Vec3 anchor;         // o ponto da junta, em relação à entidade e multiplicado pela escala dela
    Vec3 axis{0, 1, 0};  // idem, sem a escala
    Vec3 otherAnchor;    // só na corda: a outra ponta, em relação a other ou, sem ele, à cena

    float min = 0; // limites em graus (hinge) ou unidades; iguais = livre. Na corda, max 0 = a distância inicial
    float max = 0;
    float twist = 0; // só em "ball" com max: graus para cada lado
    float spring = 0;  // os limites cedem, como um elástico: oscilações por segundo; 0 = rígidos
    float damping = 0.3f; // quanto o elástico para de balançar: 0 nunca, 1 de imediato
    float friction = 0; // força contrária ao movimento, em N ou N·m

    StringId motor{"off"}; // "off", "speed" (mantém a velocidade goal) ou "position" (vai até goal)
    float goal = 0;        // graus ou unidades, por segundo se for velocidade
    float force = 0;       // máxima do motor, em N ou N·m; 0 = a que for preciso

    float breakForce = 0; // acima disto, em N, a junta se rompe; 0 = nunca
    bool collide = false; // os dois barram um ao outro

    float width = 0.08f; // da corda desenhada; 0 = invisível
    Color8 color{139, 111, 71};

    uint32_t target = 0; // Networked::id do outro, no lugar do nome. O servidor preenche
    Entity with;         // o mesmo, neste computador; não vai para arquivo nem rede

    template <class V>
    void fields(V& v) {
        v("type", type);
        v("other", other);
        v("anchor", anchor);
        v("axis", axis);
        v("otherAnchor", otherAnchor);
        v("min", min);
        v("max", max);
        v("twist", twist);
        v("spring", spring);
        v("damping", damping);
        v("friction", friction);
        v("motor", motor);
        v("goal", goal);
        v("force", force);
        v("breakForce", breakForce);
        v("collide", collide);
        v("width", width);
        v("color", color);
        v("target", target);
    }
    bool operator==(const Joint&) const = default;
};

// A outra ponta: joint.with se ainda existir, senão a entidade de nome joint.other mais próxima de holder.
// Inválida se a junta for com a cena ou se não a encontrar.
Entity findOther(World& world, Entity holder, const Joint& joint);

} // namespace eng
