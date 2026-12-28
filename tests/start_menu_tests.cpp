#include "check.h"

#include <imgui.h>
#include <start_menu.h>

#include <initializer_list>
#include <optional>
#include <string>

using namespace eng;

namespace {

// O ImGui sem janela: só a lógica da tela.
struct Stage {
    Game game;
    StartMenu menu{game};
    Input input;
    net::Seconds now = 0;

    Stage() {
        game.name = "Teste";
        game.id = "teste";
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {1280, 720};
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.Fonts->AddFontFromFileTTF(UI_FONT, 15);
        for (int i = 0; i < 3; ++i) frame();
    }
    ~Stage() {
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) texture->SetStatus(ImTextureStatus_Destroyed);
        ImGui::DestroyContext();
    }
    std::optional<Match> frame() {
        ImGui::GetIO().DeltaTime = 1.0f / 60;
        now += 1.0 / 60;
        ImGui::NewFrame();
        auto choice = menu.draw(input, now);
        ImGui::Render();
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            texture->SetTexID(1);
            texture->SetStatus(ImTextureStatus_OK);
        }
        return choice;
    }
    // Aperta e solta; devolve a escolha feita no caminho.
    std::optional<Match> keys(std::initializer_list<ImGuiKey> list) {
        std::optional<Match> result;
        for (const ImGuiKey key : list)
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddKeyEvent(key, down);
                for (int i = 0; i < 2; ++i)
                    if (auto choice = frame()) result = choice;
            }
        return result;
    }
    std::optional<Match> pads(std::initializer_list<GamepadButton> list) {
        std::optional<Match> result;
        input.gamepads.resize(1);
        for (const GamepadButton button : list)
            for (const bool down : {true, false}) {
                input.gamepads[0].buttons[static_cast<size_t>(button)] = down;
                for (int i = 0; i < 3; ++i)
                    if (auto choice = frame()) result = choice;
            }
        return result;
    }
};

using Kind = Match::Kind;

void keyboard() {
    {
        Stage stage;
        const auto choice = stage.keys({ImGuiKey_Enter});
        CHECK(choice && choice->kind == Kind::Solo);
    }
    {
        Stage stage;
        const auto choice = stage.keys({ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_Enter});
        CHECK(choice && choice->kind == Kind::Host && choice->password.empty());
    }
    { // com senha: o campo fica logo acima do botão
        Stage stage;
        stage.keys({ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_UpArrow, ImGuiKey_Enter});
        ImGui::GetIO().AddInputCharactersUTF8("abre-te");
        stage.frame();
        const auto choice = stage.keys({ImGuiKey_Enter});
        CHECK(choice && choice->kind == Kind::Host && choice->password == "abre-te");
    }
    Stage stage;
    stage.keys({ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Enter});
    CHECK(stage.menu.quit());
}

void joining() {
    Stage stage;
    stage.keys({ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Enter});
    ImGui::GetIO().AddInputCharactersUTF8("192.168.0.7");
    stage.frame();
    const auto choice = stage.keys({ImGuiKey_Enter});
    CHECK(choice && choice->kind == Kind::Join && choice->address == "192.168.0.7");

    stage.menu.explain("não respondeu"); // volta para o começo, e o Enter escolhe de novo
    for (int i = 0; i < 3; ++i) stage.frame();
    stage.keys({ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_Escape, ImGuiKey_Escape});
    const auto again = stage.keys({ImGuiKey_Enter});
    CHECK(!stage.menu.quit() && again && again->kind == Kind::Solo);
}

// Depois de uma falha volta à tela de entrar, com o endereço; e só oferece confiar se o servidor mudou.
void retrying() {
    using Problem = StartMenu::Problem;
    for (const Problem problem : {Problem::Other, Problem::WrongServer, Problem::Password}) {
        Stage stage;
        const Match last{.kind = Kind::Join, .address = "jogo.com", .password = "x"};
        stage.menu.explain("motivo", last, problem);
        for (int i = 0; i < 3; ++i) stage.frame();
        const bool changed = problem == Problem::WrongServer;
        if (changed) stage.keys({ImGuiKey_UpArrow});
        if (problem == Problem::Password) { // o cursor já está no campo da senha
            ImGui::GetIO().AddInputCharactersUTF8("nova");
            stage.frame();
        }
        const auto choice = stage.keys({ImGuiKey_Enter});
        CHECK(choice && choice->kind == Kind::Join && choice->address == "jogo.com" && choice->trustNew == changed);
        CHECK(problem != Problem::Password || (choice && choice->password == "nova"));
    }
}

void gamepad() {
    using enum GamepadButton;
    Stage stage;
    const auto choice = stage.pads({DpadDown, South, South});
    CHECK(choice && choice->kind == Kind::Host);
}

} // namespace

int main() {
    keyboard();
    joining();
    retrying();
    gamepad();
    return testResult();
}
