#pragma once
#include "overlay.h"
#include "workspace.h"

#include <engine/ecs/world.h>
#include <engine/terrain/brush.h>
#include <engine/terrain/data.h>

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>

namespace eng {

// Pincéis para esculpir e pintar o terreno da cena. Cada passada vira um passo do histórico.
class TerrainTool {
public:
    void panel(Workspace& workspace); // dentro da janela "Terreno"

    bool active() const { return active_; } // o clique na cena é do pincel
    bool painting() const { return stroke_.has_value(); }
    void release() { active_ = false; }
    void reset(); // o projeto ou o arquivo mudou

    // Sobre a imagem da cena, uma vez por quadro.
    void use(Workspace& workspace, const Projection& view, ImDrawList& list, bool hovered, float seconds);

private:
    struct Stroke { // do apertar ao soltar o botão
        std::shared_ptr<TerrainData> data;
        std::string label;
        Brush brush;
        Vec3 last; // relativo ao centro do terreno
        GridRect area;
        float time = 0;
    };

    void begin(std::shared_ptr<TerrainData> data, Vec3 at);
    void finish(Workspace& workspace);

    Brush brush_;
    uint32_t ground_ = 0; // canal escolhido em cada uma das duas pinturas
    uint32_t plant_ = 0;
    bool active_ = false;
    std::optional<Stroke> stroke_;

    // Como o terreno estava antes da passada: só o pedaço mexido vai para o histórico.
    std::optional<TerrainData> before_;
    std::shared_ptr<const TerrainData> beforeOf_;
};

// O terreno da seleção ou, sem ele, o primeiro da cena. Inválida se não houver.
Entity chosenTerrain(Workspace& workspace);

} // namespace eng
