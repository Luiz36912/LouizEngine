#pragma once
#include <filesystem>

struct ImFont;

namespace eng {

// Uma fonte de pontos (engine/gui/dot_font.h) para o Dear ImGui, que a desenha em cada tamanho pedido. file: o .json. Lança std::runtime_error com o motivo.
ImFont* addDotLetters(const std::filesystem::path& assetDir, const std::filesystem::path& file);

} // namespace eng
