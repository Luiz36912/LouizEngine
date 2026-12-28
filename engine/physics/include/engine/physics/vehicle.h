#pragma once
#include <engine/core/math.h>
#include <engine/ecs/world.h>

#include <algorithm>
#include <vector>

namespace eng {

// Corpo "dynamic" sobre rodas. As rodas são filhos com Wheel; a frente é -Z.
struct Vehicle {
    float acceleration = 9;  // unidades por segundo, por segundo; 0 = sem motor, como um reboque
    float topSpeed = 28;     // unidades por segundo
    float reverseSpeed = 9;
    float brakes = 18;       // como acceleration
    Vec3 balance{0, -0.4f, 0}; // centro de massa em relação ao do corpo; quanto mais baixo, menos tomba
    float maxTilt = 60;      // graus até onde pode inclinar; 180 = pode capotar
    bool leans = false;      // fica em pé e se inclina nas curvas, como uma moto

    template <class V>
    void fields(V& v) {
        v("acceleration", acceleration);
        v("topSpeed", topSpeed);
        v("reverseSpeed", reverseSpeed);
        v("brakes", brakes);
        v("balance", balance);
        v("maxTilt", maxTilt);
        v("leans", leans);
    }
    bool operator==(const Vehicle&) const = default;
};

// Roda de um Vehicle. O Transform é o centro dela com o veículo parado. Não precisa de Body.
struct Wheel {
    float radius = 0.4f;
    float width = 0.3f;
    float steer = 0;          // graus até onde vira; negativo vira ao contrário, como em rodas de trás
    bool drive = true;        // recebe a força do motor
    float suspension = 0.3f;  // quanto sobe e desce; quanto maior, mais macia
    float grip = 1;           // aderência: 0.5 escorrega como em chuva

    template <class V>
    void fields(V& v) {
        v("radius", radius);
        v("width", width);
        v("steer", steer);
        v("drive", drive);
        v("suspension", suspension);
        v("grip", grip);
    }
    bool operator==(const Wheel&) const = default;
};

// O que se pede a um veículo.
struct Pedals {
    float gas = 0;   // -1 a 1; contra o movimento, freia
    float steer = 0; // -1 a 1; positivo vira para a direita
    bool handbrake = false;
    bool parked = true; // ninguém dirige: fica freado

    bool operator==(const Pedals&) const = default;
};

// O que o veículo está fazendo, para a aparência e para os scripts. A engine preenche.
struct Driving {
    float steer = 0; // das rodas da frente: -1 a 1
    float gas = 0;
    bool brake = false;

    template <class V>
    void fields(V& v) {
        v("steer", steer);
        v("gas", gas);
        v("brake", brake);
    }
    bool operator==(const Driving&) const = default;
};

inline constexpr size_t kMaxWheels = 12;

// Tudo que muda em um veículo de um passo para outro.
struct VehicleState {
    Vec3 position;
    Quat rotation;
    Vec3 velocity;
    Vec3 spin;       // radianos por segundo
    float steer = 0; // já suavizado
    float rpm = 0;
    std::vector<float> wheels; // radianos por segundo de cada uma, na ordem de wheelsOf()
};

// Roda desenhada, só no computador de quem vê: guarda o lugar de verdade enquanto Transform mostra a roda girando.
struct WheelPose {
    Vec3 rest;
    Quat restRotation;
    Vec3 shown; // o que foi escrito em Transform; diferente = alguém a moveu
    Vec3 last;  // centro na cena, no quadro anterior
    float angle = 0;
    float height = 0; // suavizada
    bool placed = false;
};

struct WheelPlace {
    Entity entity;
    Wheel wheel;
    Vec3 position; // em relação ao veículo, sem escala
};
// As rodas de um veículo, da frente para trás.
std::vector<WheelPlace> wheelsOf(World& world, Entity vehicle);

} // namespace eng
