#pragma once
#include <engine/core/math.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace eng {

// Pontos no ar que guardam a luz que chega de cada lado, em três grades em volta da câmera, da mais fina à
// mais larga. A grade anda com a câmera sem mover o que já foi calculado: cada ponto do mundo tem um lugar fixo na
// memória, que se repete a cada kWidth pontos. Aqui fica só a conta; quem desenha é SurroundingsPass.
class LightProbes {
public:
    static constexpr int32_t kWidth = 16; // e profundidade
    static constexpr int32_t kHeight = 8;
    static constexpr uint32_t kLevels = 3;
    static constexpr uint32_t kPerLevel = kWidth * kHeight * kWidth;
    static constexpr uint32_t kCount = kPerLevel * kLevels;
    static constexpr std::array<float, kLevels> kSpacing{1, 3, 9};
    static constexpr uint32_t kSettled = 3; // medidas até a luz que foi e voltou das paredes se acertar

    // O ponto n fica em (n + kShift) espaçamentos: fora de medidas redondas, em que costumam estar chão e paredes.
    static constexpr Vec3 kShift{0.25f, 0.35f, 0.25f};
    struct Level { // mesmo layout em shaders/frame.slangh
        int32_t x = 0, y = 0, z = 0; // o primeiro ponto
        float spacing = 1;
    };
    struct Turn { // a vez de um ponto ser medido
        uint32_t slot = 0;
        Vec3 position;
        float blend = 1; // quanto a medida nova pesa sobre a antiga
    };

    LightProbes();
    void forget();  // nada do que foi medido vale mais
    void refresh(); // a luz mudou de repente: mede tudo de novo, mostrando o antigo até lá
    void move(Vec3 eye);

    const std::array<Level, kLevels>& levels() const { return levels_; }
    std::span<const uint32_t> cleared() const { return cleared_; } // lugares a esvaziar; vale até o próximo move()

    // Os próximos a medir, do mais urgente ao menos. Só conta como medido o que passar por measured().
    std::span<const Turn> next(Vec3 eye, uint32_t count);
    void measured(const Turn& turn);
    bool settled() const { return unsettled_ == 0; }

    static uint32_t slotOf(uint32_t level, int32_t x, int32_t y, int32_t z);

private:
    struct Probe {
        int32_t x = INT32_MIN, y = 0, z = 0;
        uint32_t measures = 0;
        uint32_t last = 0; // vez em que foi medido
        bool hurried = false;
    };
    struct Ranked {
        float score = 0;
        uint32_t slot = 0;
    };

    std::array<Level, kLevels> levels_;
    std::vector<Probe> probes_;
    std::vector<uint32_t> cleared_;
    std::vector<Ranked> ranked_;
    std::vector<Turn> turns_;
    uint32_t turn_ = 0;
    uint32_t unsettled_ = kCount;
};

// Faces de um cubo (+X -X +Y -Y +Z -Z, um bit cada) em que uma esfera aparece, vista do centro dele.
uint32_t facesTouched(Vec3 offset, float radius);

} // namespace eng
