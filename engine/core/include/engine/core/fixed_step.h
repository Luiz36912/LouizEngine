#pragma once
#include <chrono>
#include <cstdint>

namespace eng {

// Converte tempo real em passos de simulação de duração constante.
// Cliente e servidor usam o mesmo passo, independente do FPS.
class FixedStep {
public:
    using Duration = std::chrono::nanoseconds;

    // maxSteps limita a recuperação após uma pausa longa; o atraso excedente é descartado.
    explicit FixedStep(uint32_t hz, uint32_t maxSteps = 8);

    // Acumula o tempo decorrido e devolve quantos passos simular agora.
    uint32_t advance(Duration elapsed);

    // Fração [0, 1) do próximo passo, para interpolar a imagem.
    double alpha() const;

    Duration step() const { return step_; }
    Duration untilNext() const { return step_ - accumulated_; }

private:
    Duration step_;
    Duration accumulated_{0};
    uint32_t maxSteps_;
};

} // namespace eng
