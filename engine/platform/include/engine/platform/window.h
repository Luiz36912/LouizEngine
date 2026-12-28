#pragma once
#include <engine/core/image.h>
#include <engine/core/types.h>
#include <engine/platform/input.h>

#include <functional>
#include <memory>
#include <string>

namespace eng {

struct WindowDesc {
    std::string title = "Louiz Engine"; // UTF-8
    Extent2D size{1280, 720};     // antes da escala de DPI do monitor
    bool background = false;      // para provas: fora da tela e da barra de tarefas, sem nunca pedir o foco, o mouse ou a tela cheia
};

// Mostra um erro em uma caixa do sistema e espera a pessoa fechar. Não precisa de janela.
void showErrorBox(const std::string& title, const std::string& message);

// Janela e seus dispositivos de entrada. Uma por processo, na thread principal.
class Window {
public:
    explicit Window(const WindowDesc& desc);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void pollEvents(); // processa o que houver e retorna
    bool shouldClose() const;
    void cancelClose(); // continua aberta, por exemplo para perguntar se quer salvar
    Extent2D size() const; // área útil em pixels; vazia se minimizada
    float scale() const; // ampliação do monitor: 1 = 100%
    NativeWindow native() const;
    void setTitle(const std::string& title); // UTF-8

    // Em tela cheia, a janela cobre o monitor em que está, na resolução dele.
    void setFullscreen(bool on);
    bool fullscreen() const;
    void resize(Extent2D size); // área útil em pixels, com a janela no meio do monitor; em tela cheia, nada muda
    Extent2D room() const;      // a maior área útil que cabe no monitor, com a borda e a barra de tarefas à vista
    void setIcon(const ImageData& image);

    const Input& input() const;

    // Recebe cada evento da biblioteca de janelas (const SDL_Event*) antes de input().
    // Só para engine/ui.
    void onNativeEvent(std::function<void(const void*)> listener);

    // Esconde e prende o cursor; o movimento continua chegando em input().
    void captureMouse(bool capture);
    bool mouseCaptured() const; // pedido e com a janela em foco: sem foco, o sistema não prende

    // Vibração (motores grave e agudo, de 0 a 1) e luz do controle (PS4/PS5).
    // Devolvem false se o controle saiu ou não tem o recurso.
    bool rumble(uint32_t gamepad, float low, float high, float seconds);
    bool setGamepadLight(uint32_t gamepad, uint8_t r, uint8_t g, uint8_t b);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
