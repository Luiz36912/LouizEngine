#pragma once
#include "overlay.h"
#include "terrain_tool.h"
#include "tiles_tool.h"
#include "workspace.h"

#include <engine/platform/window.h>
#include <engine/scene_renderer/scene_renderer.h>

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace eng {

struct ToolOptions {
    Tool tool = Tool::Move;
    bool local = false; // eixos do objeto em vez dos do mundo
    bool snap = false;
    float moveSnap = 0.5f;
    float turnSnap = 15;    // graus
    float scaleSnap = 0.25f; // fração
};

// Painel que mostra a cena: câmera, seleção com o mouse e alças. Durante o teste do jogo,
// só mostra a imagem.
class Viewport {
public:
    // device deve viver mais que este objeto.
    explicit Viewport(rhi::Device& device) : device_(device) {}
    ~Viewport() { device_.destroy(target_.texture); }
    Viewport(const Viewport&) = delete;
    Viewport& operator=(const Viewport&) = delete;

    // Dentro de uma janela do ImGui. playing = câmera do jogo em teste, se houver.
    void draw(Workspace& workspace, SceneRenderer& renderer, Window& window, const ToolOptions& tools,
              TerrainTool& terrain, TilesTool& tiles, const Camera* playing, float seconds);
    // Antes de Ui::draw(), se a imagem apareceu neste quadro.
    RenderStats render(rhi::CommandList& commands, SceneRenderer& renderer, const SceneSettings& settings, World& world,
                        Entity hidden = {}, std::span<const Instance> overlay = {});

    void hide() { visible_ = clicked_ = false; } // no lugar de draw() quando o painel está escondido
    bool visible() const { return visible_; }
    ImVec2 corner() const { return corner_; } // da imagem, na tela
    ImVec2 size() const { return size_; }
    const Camera& camera() const { return shown_; }
    void toImage(float& x, float& y) const; // de fração da janela do programa para fração da imagem
    bool busy() const { return drag_.has_value(); } // arrastando uma alça
    bool flying() const { return flying_; }
    bool clicked() const { return clicked_; }       // neste quadro
    Vec3 insertPoint() const { return insertPoint_; } // onde pôr objetos novos
    void frame(const Workspace& workspace, SceneRenderer& renderer); // aproxima a câmera da seleção
    void resetCamera(Workspace& workspace); // cenas com mapas de blocos abrem na vista 2D
    // Vista 2D: de frente para o plano XY, sem perspectiva.
    bool flat() const { return flat_; }
    void setFlat(bool flat);

private:
    static constexpr Camera kStart{.position = {22, 14, 34}, .yaw = radians(32), .pitch = radians(-14)};

    void resize(ImVec2 size);
    void moveFlat(Window& window, bool hovered);
    void moveCamera(Window& window, bool hovered, float seconds);
    void edit(Workspace& workspace, SceneRenderer& renderer, const Projection& view, const ToolOptions& tools, bool hovered);
    void drawSelection(Workspace& workspace, SceneRenderer& renderer, const Projection& view, ImDrawList& list);

    struct Pick {
        ObjectId object = 0;
        Vec3 point;
    };
    Pick pick(Workspace& workspace, SceneRenderer& renderer, const Projection& view, ImVec2 pixel) const;

    rhi::Device& device_;
    RenderTarget target_;
    ImVec2 corner_;
    ImVec2 size_;
    bool visible_ = false;
    bool clicked_ = false;

    Camera camera_ = kStart;
    bool flat_ = false;
    Camera other_ = kStart; // a da vista 3D, enquanto a 2D está em uso
    Vec3 center_;           // da vista 2D
    float height_ = 20;     // o que ela mostra de alto a baixo
    Camera shown_ = kStart; // a do jogo, durante o teste
    float speed_ = 15; // unidades por segundo
    bool flying_ = false;
    bool panning_ = false;
    Vec3 insertPoint_;

    std::optional<GizmoDrag> drag_;
    Handle handle_ = Handle::None;
    std::vector<std::pair<ObjectId, Transform>> dragged_; // posição no mundo antes do arrasto
};

} // namespace eng
