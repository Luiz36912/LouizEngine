#pragma once
#include <engine/renderer/renderer.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace eng {

// Mistura bytes a um resumo de 64 bits; serve só para notar mudanças.
uint64_t mix(uint64_t hash, std::span<const std::byte> data);

// Escolhe as lâmpadas que fazem sombra e o lugar de cada uma no mapa, que é uma pilha de camadas. Um facho usa
// uma camada; uma lâmpada para todos os lados, seis. Quem continua escolhida continua no mesmo lugar: a camada
// só é redesenhada quando algo muda ao alcance da lâmpada.
class LampShadows {
public:
    static constexpr uint32_t kFaces = 6; // +X -X +Y -Y +Z -Z, na mesma ordem do shader
    static constexpr uint32_t kMargin = 8; // texels em volta de cada face, para o filtro e o afastamento da superfície

    // Uma lâmpada pintada usa dois lugares: em um, só o que não tem luz própria, que faz a sombra; no outro, só o cenário, para saber aonde ela chega.
    enum class Part : uint32_t { All, Movers, Scenery };
    struct Chosen {
        uint32_t lamp = 0; // índice na lista recebida
        Part part = Part::All;
        uint32_t layer = 0; // a primeira
        uint32_t faces = 1;
        float strength = 1; // chega a 0 antes de a lâmpada perder a vez, para a sombra não sumir de repente
        float texel = 0;    // tamanho de um texel a cada unidade de distância
    };

    void reset(uint32_t layers, uint32_t resolution); // múltiplo de kFaces; 0 = sem sombras
    // candidates: índices das lâmpadas à vista; unseen, os das que só iluminam o que está em volta, com menos direito.
    // painted: por lâmpada, quanto vale a sombra das pintadas; 0 = nada a fazer. seconds: desde a última vez; uma pintada recém-escolhida entra aos poucos.
    void choose(Vec3 eye, std::span<const Lamp> lamps, std::span<const uint32_t> candidates, std::span<const uint32_t> unseen = {}, std::span<const float> painted = {},
                float seconds = 1);

    std::span<const Chosen> chosen() const { return chosen_; }
    std::span<const Mat4> matrices() const { return matrices_; } // uma por camada
    // contents resume o que faz sombra na camada. true = precisa ser redesenhada, e já conta como feita.
    bool changed(uint32_t layer, uint64_t contents);

private:
    struct Ranked {
        float score = 0;
        uint32_t lamp = 0;
    };

    bool place(std::span<const Lamp> lamps, bool keep);
    void aim(const Lamp& lamp, Chosen& chosen);

    uint32_t resolution_ = 1;
    std::vector<Ranked> ranked_;
    std::vector<Chosen> chosen_;
    std::vector<Mat4> matrices_;
    std::vector<uint64_t> owners_; // resumo da lâmpada que ocupa cada camada; 0 = livre
    std::vector<uint64_t> drawn_;  // resumo do que está desenhado; 0 = nada
    std::vector<bool> taken_;
    std::vector<std::pair<uint64_t, float>> kept_; // as pintadas da última vez, com a força de cada uma
    std::vector<std::pair<uint64_t, float>> before_;
};

} // namespace eng
