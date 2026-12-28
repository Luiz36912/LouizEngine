#pragma once
#include <engine/animation/pose.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// O que um script dá pronto a um corpo, no lugar do que está no arquivo: a pose, o peso das formas e a cor das partes. Os dados são do jeito
// que vão pela rede.
namespace eng {

// numbers: por parte, na ordem de rig.nodes, o giro (x y z w); ou ele e o lugar (x y z); ou os dois e o tamanho em cada eixo da parte (x y z),
// em que 1 é o de repouso e 0 não aparece. Lança std::invalid_argument se a conta não fechar, se houver número inválido ou se não couber em um pacote.
std::vector<std::byte> packPose(std::span<const float> numbers, size_t parts);

// A matriz de cada parte, no espaço do modelo. relative: os dados são de cada parte em relação à de cima, e o tamanho passa para as de baixo;
// senão, ao modelo, e não passa. Sem lugar nos dados, as partes continuam presas umas às outras como em repouso. mix: de before (0) a data (1).
// Falso se data não for deste modelo.
bool placePose(const Rig& rig, std::span<const std::byte> data, bool relative, std::vector<Mat3x4>& nodes,
               std::span<const std::byte> before = {}, float mix = 1);

// weights: um por forma, na ordem de rig.shapes; as que faltarem ficam em zero. Lança std::invalid_argument, como packPose().
std::vector<std::byte> packShapes(std::span<const float> weights, size_t shapes);
// Os pesos de um corpo, um por forma: os do arquivo, se data for vazio ou de outro modelo.
void readShapes(const Rig& rig, std::span<const std::byte> data, std::span<float> weights, std::span<const std::byte> before = {}, float mix = 1);

inline constexpr uint32_t kNoTint = 0xFFFFFF;
// colors: 0xRRGGBB por parte, na ordem de rig.nodes. Vazio se nenhuma muda de cor.
std::vector<std::byte> packTints(std::span<const uint32_t> colors);
std::vector<uint32_t> readTints(std::span<const std::byte> data, size_t parts); // vazio se data não for deste modelo

} // namespace eng
