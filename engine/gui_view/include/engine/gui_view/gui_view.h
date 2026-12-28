#pragma once
#include <engine/audio/audio.h>
#include <engine/ecs/world.h>
#include <engine/gui/quads.h>
#include <engine/gui/resolve.h>
#include <engine/platform/input.h>
#include <engine/renderer/camera.h>
#include <engine/rhi/device.h>
#include <engine/video_player/video_player.h>

#include <imgui.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace eng {

// Mostra as telas de um jogo em um pedaço de uma janela do ImGui. Use entre Ui::begin() e
// Ui::end(), e destrua antes de Ui.
class GuiView {
public:
    // device e audio devem viver mais que este objeto. audio: para os vídeos e os botões; pode ser nullptr.
    GuiView(rhi::Device& device, Audio* audio, std::filesystem::path assetDir);
    ~GuiView();
    GuiView(const GuiView&) = delete;
    GuiView& operator=(const GuiView&) = delete;

    // O componente Label das entidades. hidden = a pessoa em primeira pessoa, por exemplo. shift: quanto a imagem de
    // uma entidade está longe do lugar dela, como a de um corpo caído; pode ser vazio.
    using Shift = std::function<Vec3(Entity)>;
    static void drawLabels(World& world, const Camera& camera, Entity hidden, ImVec2 corner, ImVec2 size, const Shift& shift = {});

    // Legendas, cada uma em uma caixa, embaixo e no centro.
    static void drawSubtitles(std::span<const std::string> texts, ImVec2 corner, ImVec2 size);

    // Os comandos do jogo, para as telas modais.
    struct Commands {
        std::function<bool(const std::string&)> pressed; // esta ação de input.json foi apertada agora? Para GuiScreen::keys e accept
        Stick move; // o direcional do jogo também passa de um botão a outro
    };
    // Devolve os cliques deste quadro, e os vídeos que terminaram. input move entre os botões com o controle; pode estar vazio.
    std::vector<GuiClick> draw(const GuiLibrary& library, const GuiState& state, const Input& input, ImVec2 corner,
                               ImVec2 size, const Commands& commands = {});

    void upload(rhi::CommandList& commands); // depois de draw(), antes de desenhar: a imagem dos vídeos

    // Do último draw():
    std::vector<const VideoPlayer*> videos() const;
    bool modal() const { return !modal_.empty(); } // há uma tela modal aberta
    bool hovered() const { return hovered_; }      // o mouse está sobre um botão ou campo
    bool typing() const { return typing_; }        // o teclado escreve em um campo
    const std::string& hint() const { return hint_; } // GuiNode::hint do botão escolhido
    float music() const { return music_; }            // GuiScreen::music das telas abertas: vale a menor

private:
    struct Image {
        rhi::TextureHandle texture; // vazia se o arquivo tiver problema
        GuiPoint size;
        double usedAt = 0; // segundos
    };
    using PieceKey = std::tuple<std::string, uint16_t, int>; // tela, peça e repetição
    struct PlayingVideo {
        std::unique_ptr<VideoPlayer> player;
        bool seen = false; // neste quadro
        bool told = false; // o fim já foi avisado
    };
    struct Figures { // de uma peça "quads"
        std::string text; // de onde elas vieram
        std::vector<GuiQuad> quads;
        std::vector<Image*> images; // de GuiElement::images; vazio = ainda não foi pedida
        size_t next = 0; // a próxima a ler com calma, antes de alguma figura precisar dela
        bool seen = false; // neste quadro
        bool told = false; // um problema já foi avisado
    };
    struct Place { // de pontos para pixels
        ImVec2 corner;
        float scale = 1;
        ImVec2 at(GuiPoint point) const { return {corner.x + point.x * scale, corner.y + point.y * scale}; }
    };

    Image& image(const std::string& asset);
    void forgetImages();
    ImFont* font(const std::string& asset);
    GuiPoint measure(const GuiNode& node, float wrap, float scale);
    void feedKeys(const Input& input, const Commands& commands, bool typed);
    void drawNodes(const GuiScreen& screen, const std::vector<GuiNode>& nodes, const Place& place, bool enabled,
                   std::vector<GuiClick>& clicks);
    void drawText(const GuiNode& node, const Place& place, Color8 color);
    bool drawVideo(const PieceKey& key, const GuiNode& node, const Place& place); // true quando termina
    void drawFigures(const PieceKey& key, const GuiNode& node, const Place& place);
    void play(const std::string& sound);
    struct Press { // o que a pessoa faz agora com um botão ou um controle deslizante
        bool clicked = false, held = false, chosen = false;
        int side = 0; // -1 ou 1: as setas para os lados, se a peça as usa
        float brightness = 1;
    };
    Press press(const GuiNode& node, const Place& place, bool enabled, bool usesSides);
    void drawPlate(const GuiNode& node, const Place& place, const Press& press); // a imagem atrás da peça
    std::string drawButton(const GuiNode& node, const Place& place, bool enabled); // o que ele envia; vazio = nada
    std::optional<float> drawSlider(const GuiNode& node, const Place& place, bool enabled); // o valor novo, se mudou
    bool drawInput(const GuiScreen& screen, const GuiNode& node, const Place& place, bool enabled);

    rhi::Device& device_;
    Audio* audio_;
    std::filesystem::path assetDir_;
    std::map<std::string, Image, std::less<>> images_;
    std::map<std::string, ImFont*, std::less<>> fonts_;
    std::map<PieceKey, PlayingVideo> videos_; // as que estão nas telas abertas
    std::map<PieceKey, Figures> figures_;     // idem
    std::map<std::string, std::map<std::string, std::string>> typed_; // por tela e campo
    std::string modal_;
    bool opening_ = false; // a tela modal acabou de chegar à frente: escolhe o primeiro botão, ou o que pedir (GuiElement::focus)
    bool focused_ = false; // neste quadro, já escolheu um
    std::string accept_;      // GuiScreen::accept dela
    ImGuiID chosen_ = 0; // o botão escolhido, com o mouse ou as setas
    ImGuiID kept_ = 0;   // o do quadro anterior: segue escolhido enquanto o mouse não está em nenhum
    bool keptSeen_ = false; // ele continua na tela
    bool pointed_ = false; // neste quadro, o mouse ou as setas estão em um botão
    bool idle_ = false;    // no anterior, não estavam
    std::string hint_;
    std::optional<float> slid_; // o último valor pedido pelo mouse, enquanto ele segura um controle deslizante
    float music_ = 1;
    bool hovered_ = false;
    bool typing_ = false;
    bool padDown_[6]{};
    bool back_ = false; // o botão de voltar do controle foi apertado neste quadro
};

} // namespace eng
