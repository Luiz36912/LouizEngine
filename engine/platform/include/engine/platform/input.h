#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Teclas pela posição física no teclado, que não muda com o idioma.
enum class Key {
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Up, Down, Left, Right,
    Space, Enter, Escape, Tab, Backspace, Shift, Control, Alt, // Shift, Control e Alt: qualquer lado
    MouseLeft, MouseRight, MouseMiddle,
    Count
};

// Botões pela posição: South é X no PlayStation e A no Xbox.
enum class GamepadButton {
    South,
    East,
    West,
    North,
    Back, // Create / View
    Guide,
    Start, // Options / Menu
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Touchpad, // clique do touchpad (PS4/PS5)
    Count
};

// Nomes usados em arquivos: "A", "7", "F1", "Space", "MouseLeft"... e "South",
// "LeftShoulder"..., como nas enumerações. Vazio se não existir.
std::optional<Key> keyFromName(std::string_view name);
std::optional<GamepadButton> gamepadButtonFromName(std::string_view name);

// Para o jogo mostrar os símbolos certos na tela.
enum class GamepadType { Generic, Xbox, PlayStation4, PlayStation5, Nintendo };

struct Stick {
    float x = 0; // -1 esquerda, 1 direita
    float y = 0; // -1 baixo, 1 cima
};

// Zera a folga central do analógico sem criar um salto na borda dela.
Stick applyDeadzone(Stick raw, float deadzone = 0.15f);

struct Gamepad {
    uint32_t id = 0; // fixo enquanto o controle estiver conectado
    GamepadType type = GamepadType::Generic;
    std::string name;
    std::array<bool, static_cast<size_t>(GamepadButton::Count)> buttons{};
    Stick left; // já com zona morta
    Stick right;
    float leftTrigger = 0; // 0 solto, 1 apertado
    float rightTrigger = 0;

    bool down(GamepadButton button) const { return buttons[static_cast<size_t>(button)]; }
};

// Estado dos dispositivos no último pollEvents().
struct Input {
    std::array<bool, static_cast<size_t>(Key::Count)> keys{};
    float mouseX = 0; // deslocamento desde o pollEvents() anterior; Y cresce para baixo
    float mouseY = 0;
    float wheel = 0; // positivo = para frente
    float cursorX = 0.5f; // lugar do mouse na imagem do jogo: 0 a 1 da esquerda para a direita
    float cursorY = 0.5f; // e de cima para baixo
    std::vector<Gamepad> gamepads; // em ordem de conexão

    bool down(Key key) const { return keys[static_cast<size_t>(key)]; }
};

} // namespace eng
