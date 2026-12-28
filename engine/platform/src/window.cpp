#include <engine/platform/window.h>

#include "gamepads.h"

#include <engine/core/log.h>

#define SDL_MAIN_HANDLED // o main() é nosso
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

constexpr int kFarAway = -16000; // fora de qualquer arranjo de monitores

[[noreturn]] void fail(const char* call) {
    throw std::runtime_error(std::format("{} falhou: {}", call, SDL_GetError()));
}

struct Library {
    Library() {
        SDL_SetMainReady();
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) fail("SDL_Init");
    }
    ~Library() { SDL_Quit(); }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;
};

// Soma a distância até first; serve porque as duas enumerações têm a mesma ordem.
Key offset(Key first, SDL_Scancode code, SDL_Scancode firstCode) {
    return static_cast<Key>(static_cast<int>(first) + (static_cast<int>(code) - static_cast<int>(firstCode)));
}

std::optional<Key> toKey(SDL_Scancode code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return offset(Key::A, code, SDL_SCANCODE_A);
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return offset(Key::Digit1, code, SDL_SCANCODE_1);
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) return offset(Key::F1, code, SDL_SCANCODE_F1);
    switch (code) {
    case SDL_SCANCODE_0: return Key::Digit0;
    case SDL_SCANCODE_UP: return Key::Up;
    case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_LEFT: return Key::Left;
    case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_RETURN: return Key::Enter;
    case SDL_SCANCODE_ESCAPE: return Key::Escape;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return Key::Shift;
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return Key::Control;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return Key::Alt;
    default: return std::nullopt;
    }
}

} // namespace

struct Window::Impl {
    Library library; // primeiro a nascer, último a morrer
    Gamepads gamepads;
    SDL_Window* window = nullptr;
    Input input;
    bool shouldClose = false;
    bool background = false; // WindowDesc::background
    std::function<void(const void*)> listener;

    ~Impl() {
        SDL_DestroyWindow(window);
        if (window) SDL_Vulkan_UnloadLibrary(); // de Window::Window
    }

    void setKey(Key key, bool down) { input.keys[static_cast<size_t>(key)] = down; }

    void moveCursor(float x, float y) {
        int width = 0;
        int height = 0;
        if (SDL_GetWindowRelativeMouseMode(window)) return; // preso: o lugar não significa nada
        if (!SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0) return;
        input.cursorX = x / static_cast<float>(width);
        input.cursorY = y / static_cast<float>(height);
    }

    void handle(const SDL_Event& event) {
        if (listener) listener(&event);
        gamepads.handle(event);
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: shouldClose = true; break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: // teclas soltas com outra janela em foco não são avisadas
            input.keys = {};
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (const auto key = toKey(event.key.scancode)) setKey(*key, event.key.down);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.button == SDL_BUTTON_LEFT) setKey(Key::MouseLeft, event.button.down);
            if (event.button.button == SDL_BUTTON_RIGHT) setKey(Key::MouseRight, event.button.down);
            if (event.button.button == SDL_BUTTON_MIDDLE) setKey(Key::MouseMiddle, event.button.down);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            input.mouseX += event.motion.xrel;
            input.mouseY += event.motion.yrel;
            moveCursor(event.motion.x, event.motion.y);
            break;
        case SDL_EVENT_MOUSE_WHEEL: input.wheel += event.wheel.y; break;
        default: break;
        }
    }
};

Window::Window(const WindowDesc& desc) : impl_(std::make_unique<Impl>()) {
    if (!SDL_Vulkan_LoadLibrary(nullptr))
        throw std::runtime_error("O driver da placa de vídeo não tem Vulkan. Instale a versão mais nova do driver.");
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0) scale = 1; // desconhecida
    const auto scaled = [&](uint32_t value) { return static_cast<int>(std::lround(static_cast<float>(value) * scale)); };
    impl_->background = desc.background;
    if (desc.background) SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    const SDL_WindowFlags kind = desc.background ? SDL_WINDOW_UTILITY | SDL_WINDOW_NOT_FOCUSABLE : SDL_WINDOW_RESIZABLE;
    const SDL_PropertiesID made = SDL_CreateProperties();
    SDL_SetStringProperty(made, SDL_PROP_WINDOW_CREATE_TITLE_STRING, desc.title.c_str());
    SDL_SetNumberProperty(made, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, scaled(desc.size.width));
    SDL_SetNumberProperty(made, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, scaled(desc.size.height));
    SDL_SetNumberProperty(made, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(kind | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY));
    if (desc.background) {
        SDL_SetNumberProperty(made, SDL_PROP_WINDOW_CREATE_X_NUMBER, kFarAway);
        SDL_SetNumberProperty(made, SDL_PROP_WINDOW_CREATE_Y_NUMBER, kFarAway);
    }
    impl_->window = SDL_CreateWindowWithProperties(made);
    SDL_DestroyProperties(made);
    if (!impl_->window) fail("SDL_CreateWindow");
    // Aberta por outro programa, como um terminal embutido, a janela pode nascer atrás dele e sem teclado nem mouse.
    if (SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, true)) {
        SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
        SDL_RaiseWindow(impl_->window);
        SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "0");
    }
}

Window::~Window() = default;

void Window::pollEvents() {
    Input& input = impl_->input;
    input.mouseX = input.mouseY = input.wheel = 0;
    SDL_Event event;
    while (SDL_PollEvent(&event)) impl_->handle(event);
    impl_->gamepads.read(input.gamepads);
}

bool Window::shouldClose() const { return impl_->shouldClose; }
void Window::cancelClose() { impl_->shouldClose = false; }
float Window::scale() const {
    const float scale = SDL_GetWindowDisplayScale(impl_->window);
    return scale > 0 ? scale : 1;
}
void Window::onNativeEvent(std::function<void(const void*)> listener) { impl_->listener = std::move(listener); }

Extent2D Window::size() const {
    if (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) return {};
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(impl_->window, &width, &height)) fail("SDL_GetWindowSizeInPixels");
    return {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}

NativeWindow Window::native() const { return {impl_->window}; }
void Window::setTitle(const std::string& title) { SDL_SetWindowTitle(impl_->window, title.c_str()); }
void Window::setIcon(const ImageData& image) {
    const auto width = static_cast<int>(image.size.width);
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(width, static_cast<int>(image.size.height), SDL_PIXELFORMAT_RGBA32,
                              const_cast<std::byte*>(image.rgba.data()), width * 4), // a SDL só lê
        SDL_DestroySurface);
    if (!surface || !SDL_SetWindowIcon(impl_->window, surface.get())) log::warn("Ícone da janela: {}", SDL_GetError());
}

void Window::setFullscreen(bool on) {
    if (impl_->background || on == fullscreen()) return;
    if (!SDL_SetWindowFullscreen(impl_->window, on)) return log::warn("Tela cheia: {}", SDL_GetError());
    SDL_SyncWindow(impl_->window);
}
bool Window::fullscreen() const { return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_FULLSCREEN) != 0; }

void Window::resize(Extent2D size) {
    if (impl_->background || fullscreen() || size.empty()) return;
    if (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MAXIMIZED) { // maximizada, ela não muda de tamanho
        SDL_RestoreWindow(impl_->window);
        SDL_SyncWindow(impl_->window);
    }
    const float density = std::max(SDL_GetWindowPixelDensity(impl_->window), 0.1f);
    const auto points = [&](uint32_t pixels) { return static_cast<int>(std::lround(static_cast<float>(pixels) / density)); };
    const int middle = static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(impl_->window)));
    if (!SDL_SetWindowSize(impl_->window, points(size.width), points(size.height))) log::warn("Tamanho da janela: {}", SDL_GetError());
    SDL_SetWindowPosition(impl_->window, middle, middle);
    SDL_SyncWindow(impl_->window);
}

Extent2D Window::room() const {
    SDL_Rect area{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(impl_->window), &area)) return size();
    int top = 0, left = 0, bottom = 0, right = 0;
    SDL_GetWindowBordersSize(impl_->window, &top, &left, &bottom, &right); // sem resposta, fica em 0
    const float density = std::max(SDL_GetWindowPixelDensity(impl_->window), 0.1f);
    const auto pixels = [&](int points) { return static_cast<uint32_t>(std::lround(static_cast<float>(std::max(points, 0)) * density)); };
    return {pixels(area.w - left - right), pixels(area.h - top - bottom)};
}

void showErrorBox(const std::string& title, const std::string& message) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
}

const Input& Window::input() const { return impl_->input; }

void Window::captureMouse(bool capture) {
    if (!impl_->background && capture != SDL_GetWindowRelativeMouseMode(impl_->window))
        SDL_SetWindowRelativeMouseMode(impl_->window, capture);
}

bool Window::mouseCaptured() const {
    return SDL_GetWindowRelativeMouseMode(impl_->window) && (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool Window::rumble(uint32_t gamepad, float low, float high, float seconds) {
    return impl_->gamepads.rumble(gamepad, low, high, seconds);
}
bool Window::setGamepadLight(uint32_t gamepad, uint8_t r, uint8_t g, uint8_t b) {
    return impl_->gamepads.setLight(gamepad, r, g, b);
}

} // namespace eng
