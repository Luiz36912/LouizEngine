#pragma once
#include <engine/gui_view/gui_view.h>
#include <engine/input/input_map.h>
#include <engine/platform/window.h>
#include <engine/renderer/camera.h>
#include <engine/rhi/device.h>
#include <engine/scene_renderer/scene_renderer.h>
#include <play/preferences.h>
#include <session/client_session.h>
#include <session/match.h>

#include <imgui.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace eng {

// Junta a sessão do jogador, os comandos, a câmera, as telas do jogo, o som, os vídeos e as legendas.
class PlayView {
public:
    // options: as de ClientSession. io e device devem viver mais que este objeto, e ele deve ser destruído antes de Ui.
    PlayView(const Game& game, net::PacketIo& io, const net::Address& server, net::Seconds now, rhi::Device& device,
             bool sound, const JoinOptions& options = {}, const Preferences& preferences = {});
    ~PlayView();
    PlayView(const PlayView&) = delete;
    PlayView& operator=(const PlayView&) = delete;

    // Uma vez por quadro, depois de Host::update() se a partida for local. input comanda o
    // jogo; nullptr quando o teclado e o mouse estão com outra coisa.
    void update(Window& window, const Input* input, net::Seconds now);
    // As telas do jogo, sobre a imagem da cena. Depois de update(), dentro de uma janela do ImGui.
    void drawScreens(ImVec2 corner, ImVec2 size, const GuiView::Shift& shift = {});

    // A imagem dos vídeos, das telas e da cena. Depois de drawScreens(), antes de renderer.render().
    void showVideos(rhi::CommandList& commands, SceneRenderer& renderer);

    void fly(const Camera& start); // solta a câmera do personagem
    const Camera& camera() const;
    Entity hidden() const; // quem não deve aparecer na imagem: a própria pessoa, em primeira pessoa
    bool quitRequested() const; // clicou em um botão com "@quit"
    std::optional<Match> takeMatch(); // a que a pessoa pediu em uma tela do jogo, com "@host", "@join" ou "@leave"
    bool searching() const;           // uma tela aberta mostra a lista "@matches", das partidas da rede local

    const Preferences& preferences() const; // a pessoa pode mudá-las em uma tela do jogo; as da janela e as da imagem, quem aplica é quem usa esta classe
    void nextPreference(std::string_view name); // como um clique em "@next nome"
    ClientSession& session();
    const InputMap& actions() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
