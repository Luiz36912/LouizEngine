#pragma once
#include <engine/animation/pose.h>

#include <cstdint>
#include <span>
#include <vector>

namespace eng {

// O que o personagem deve fazer agora. Animações são índices em Rig::clips; -1 = nenhuma.
struct AnimatorInput {
    int clip = -1; // se houver, vale no lugar do andar
    float speed = 1;
    bool loop = true;
    float blend = 0.2f; // segundos até trocar por completo
    float start = 0;    // segundos: de onde o clip parte; com speed negativa, conta do fim
    uint32_t again = 0; // quando muda, o mesmo clip começa de novo

    bool walks = false; // usa os campos abaixo
    int idle = -1;
    int walk = -1;
    int run = -1;
    int air = -1;
    float walkSpeed = 2; // velocidades em que os pés não escorregam
    float runSpeed = 8;
    float pace = 0; // velocidade atual no chão
    bool grounded = true;

    int action = -1; // toca uma vez, por cima do resto, quando times muda
    int part = -1;   // nó: a ação só move ele e os que dependem dele
    uint32_t times = 0;
};

// Decide o que tocar e mistura as trocas, para um personagem.
class Animator {
public:
    void update(const Rig& rig, const AnimatorInput& input, float seconds);
    // Matriz de cada nó no espaço do modelo.
    void evaluate(const Rig& rig, std::vector<Mat3x4>& nodes) const;
    bool acting() const { return action_.clip >= 0; }

private:
    static constexpr int kRest = -1;
    static constexpr int kGround = -2; // parado, andando ou correndo, conforme a velocidade

    struct Layer {
        int what = kRest; // kRest, kGround ou um clip
        float time = 0;
        bool loop = true;
        float shown = 1; // de 0 a 1, por cima das anteriores
        float blend = 0; // segundos para chegar a 1
    };
    struct Action {
        int clip = -1;
        int part = -1;
        float time = 0;
    };

    void updateGround(const Rig& rig, const AnimatorInput& input, float seconds);
    void sampleLayer(const Rig& rig, const Layer& layer, Pose& pose) const;
    void sampleGround(const Rig& rig, Pose& pose) const;

    std::vector<Layer> layers_; // da mais antiga para a atual
    Action action_;
    uint32_t times_ = 0;
    uint32_t again_ = 0;
    bool started_ = false;
    float fallTime_ = 0;

    // Andar
    int idle_ = -1;
    int walk_ = -1;
    int run_ = -1;
    float idleTime_ = 0;
    float step_ = 0;  // posição no ciclo dos passos, de 0 a 1
    float pace_ = 0;  // suavizada
    float going_ = 0; // 0 parado, 1 andando
    float running_ = 0; // 0 andando, 1 correndo
};

} // namespace eng
