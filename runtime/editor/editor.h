#pragma once
#include "asset_list.h"
#include "console.h"
#include "field_editor.h"
#include "hierarchy.h"
#include "part_preview.h"
#include "terrain_tool.h"
#include "tiles_tool.h"
#include "viewport.h"
#include "walk_overlay.h"
#include "workspace.h"

#include <engine/platform/window.h>
#include <engine/scene_renderer/scene_renderer.h>
#include <play/play_view.h>
#include <session/host.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace eng {

// O programa inteiro, menos a janela. Por quadro: update(), entre Ui::begin() e Ui::end(),
// e render(), antes de Ui::draw().
class Editor {
public:
    // window e device devem viver mais que este objeto. Lança se o jogo não abrir.
    Editor(Window& window, rhi::Device& device, const std::filesystem::path& root, bool sound);

    void update(float seconds);
    void render(rhi::CommandList& commands);

    bool finished() const { return finished_; }
    void play(); // testa a cena como está, sem salvar
    void stop();
    bool playing() const { return play_ != nullptr; }
    PlayView* playView() { return play_ ? &play_->view : nullptr; } // do teste em andamento
    void askExport(const std::filesystem::path& output = {}); // abre a janela de exportação
    void showWalkable(bool show); // por onde o personagem escolhido, ou o jogador, consegue andar
    void setQuality(Quality quality); // só do que o editor mostra
    Workspace& workspace() { return project_->workspace; }
    Viewport& viewport() { return viewport_; }

private:
    // Uma cópia da cena, jogada aqui mesmo por um jogador.
    struct PlayTest {
        PlayTest(Game source, rhi::Device& device, bool sound);
        Game game;
        Host host;
        PlayView view;
        net::Seconds time = 0; // para enquanto está em pausa
        bool paused = false;
    };
    // Tudo que depende do jogo aberto.
    struct Project {
        Project(rhi::Device& device, const std::filesystem::path& root, Quality quality);
        Workspace workspace;
        PartPreview parts;
        TerrainSource terrains(); // com as mudanças ainda não salvas
        TilesSource tiles();      // idem
        std::unique_ptr<SceneRenderer> makeRenderer(rhi::Device& device, Quality quality);
        AssetList assets;
        FieldEditor fields;
        std::unique_ptr<SceneRenderer> renderer;
        Hierarchy hierarchy;
    };

    void updatePlay(float seconds);
    void menu();
    void toolbar();
    void shortcuts();
    void panels(float seconds);
    void filesPanel();
    void dialogs();
    void exportDialog();
    void open(const std::filesystem::path& root);
    void openFile(const std::string& file); // do mesmo jogo, como "scenes/main.json"
    void nameDialog();
    void terrainDialog();
    void tilesDialog();
    void serveRequests(); // dos painéis
    void save(); // pergunta antes se o arquivo mudou por fora
    void whenSaved(std::function<void()> action); // pergunta se há mudanças não salvas
    void reveal(ObjectId object);
    void updateTitle();
    bool painting() const { return terrain_.painting() || tiles_.painting(); } // uma passada em andamento
    void releaseBrushes();
    std::span<const Instance> walkable(); // onde dá para andar, se pedido no menu

    Window& window_;
    rhi::Device& device_;
    Quality quality_;
    Console console_;
    std::unique_ptr<Project> project_;
    Viewport viewport_;
    ToolOptions tools_;
    TerrainTool terrain_;
    TilesTool tiles_;
    std::optional<WalkOverlay> walk_;
    bool showWalkable_ = false;
    std::unique_ptr<PlayTest> play_;
    std::unique_ptr<PlayTest> finishedPlay_; // o quadro atual ainda pode usar as imagens dele
    bool sound_;
    bool gameFocus_ = false; // teclado e mouse vão para o jogo
    bool finished_ = false;
    RenderStats stats_;
    float elapsed_ = 0; // desde o quadro anterior
    ObjectId revealed_ = 0;

    std::function<void()> afterSaving_; // à espera da resposta sobre salvar
    std::function<void()> requested_;   // pode trocar o projeto: só no fim do quadro
    bool askSave_ = false;
    bool askOverwrite_ = false;
    bool askOpen_ = false;
    bool askExport_ = false;
    std::string exportPath_;
    bool exportServer_ = false;
    std::string exportMessage_; // o que deu errado, ou o resultado
    std::filesystem::path exported_; // vazia = ainda não
    std::string openPath_;
    enum class Naming { None, Scene, Object } naming_ = Naming::None; // o que a janela de nome vai criar
    bool askName_ = false;
    std::string newName_;
    std::string nameError_;
    ObjectId reusing_ = 0;
    bool askTerrain_ = false;
    bool terrainDone_ = false; // criado: fecha a janela
    NewTerrain newTerrain_;
    bool askTiles_ = false;
    bool tilesDone_ = false;
    NewTiles newTiles_;
    std::string lastScene_; // jogada enquanto um objeto reutilizável está aberto
    std::string title_;
};

} // namespace eng
