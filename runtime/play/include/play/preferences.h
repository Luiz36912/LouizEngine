#pragma once
#include <engine/core/json.h>
#include <engine/core/types.h>
#include <engine/renderer/renderer.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// O que a pessoa escolheu para si, em qualquer partida. As telas dos jogos mudam cada uma pelo nome: veja docs/configuracoes.md.
struct Preferences {
    bool subtitles = true;
    std::string language; // das legendas; vazio = o do sistema

    bool fullscreen = false;
    Extent2D window; // área útil, em pixels; vazia = a de partida
    bool vsync = true;
    std::string quality = "auto"; // conforme a placa de vídeo; ou low, medium, high
    std::optional<bool> smoothEdges, ambientOcclusion, bloom, indirectLight, reflections; // no lugar do que a qualidade traz
    int brightness = 100; // em %, como os seguintes

    int volume = 100; // de tudo
    int music = 100;
    int effects = 100;
    int voices = 100;

    int mouse = 100; // velocidade com que ele gira a câmera
    bool invertLook = false;

    bool operator==(const Preferences&) const = default;
};

// O que depende do computador e do momento.
struct Computer {
    Quality suggested = Quality::High; // o que "auto" quer dizer aqui
    Extent2D window;                   // o tamanho dela agora
    Extent2D room;                     // o maior que cabe no monitor
};

const std::vector<std::string_view>& preferenceNames();
Json preferenceValue(const Preferences& preferences, std::string_view name, const Computer& computer); // para as telas; nulo se o nome não existir
// Devolvem false se o nome não existir ou o valor não servir. Trocar a qualidade desfaz as escolhas de acabamento.
bool setPreference(Preferences& preferences, std::string_view name, std::string_view value);
bool stepPreference(Preferences& preferences, std::string_view name, int way, const Computer& computer); // way: 1 = a próxima escolha, -1 = a anterior

GraphicsOptions graphicsOptions(const Preferences& preferences, Quality suggested);

// Sem o arquivo, ou com ele estragado, valem as de partida. Com file vazio, nada é lido nem gravado.
Preferences loadPreferences(const std::filesystem::path& file);
void savePreferences(const std::filesystem::path& file, const Preferences& preferences); // com problema, só avisa

} // namespace eng
