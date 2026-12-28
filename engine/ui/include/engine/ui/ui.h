#pragma once
#include <engine/rhi/device.h>

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace eng {

class Window;

// Liga o Dear ImGui à janela e aos gráficos. Um por processo. Por quadro: begin(),
// chamadas ImGui::, end() e, se houver imagem, draw().
class Ui {
public:
    // window e device devem viver mais que este objeto. resourceDir tem shaders/ e fonts/.
    // layoutFile guarda a posição dos painéis; vazio = não guarda.
    Ui(Window& window, rhi::Device& device, const std::filesystem::path& resourceDir,
       const std::filesystem::path& layoutFile);
    ~Ui();
    Ui(const Ui&) = delete;
    Ui& operator=(const Ui&) = delete;

    void begin(); // depois de Window::pollEvents()
    void end();
    // Na tela inteira, em um passe próprio: sobre uma cor, ou por cima do que já foi desenhado.
    void draw(rhi::CommandList& commands, rhi::Color background);
    void drawOver(rhi::CommandList& commands);

private:
    void updateTextures(rhi::CommandList& commands);
    void drawPass(rhi::CommandList& commands, rhi::PassDesc pass);
    rhi::PipelineHandle pipelineFor(uint32_t look);

    Window& window_;
    rhi::Device& device_;
    std::string layoutFile_; // o ImGui guarda só o ponteiro
    std::vector<std::byte> shader_;
    rhi::PipelineHandle pipeline_;
    rhi::PipelineHandle cover_, subtract_; // de uiFigure(), criados no primeiro uso
    std::vector<rhi::TextureHandle> textures_;
};

// Para ImGui::Image(): texturas de createTexture() ou createColorTarget(). sharp: os pontos dela inteiros, sem misturar os vizinhos.
ImTextureRef uiTexture(rhi::TextureHandle texture, bool sharp = false);

// Idem, para uma figura desenhada com os números da imagem, e não com luz, como nos editores de imagens e nos consoles antigos.
// Sem textura, é só a cor. A opacidade é a força com que ela cobre, soma ou subtrai. bright: nas cores, 128 vale 1.
enum class UiBlend : uint8_t { Cover, Add, Subtract };
ImTextureRef uiFigure(rhi::TextureHandle texture, bool sharp, UiBlend blend, bool bright);

} // namespace eng
