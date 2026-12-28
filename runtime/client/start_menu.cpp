#include "start_menu.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

constexpr float kWidth = 360; // em pontos, antes da escala do monitor

void sendGamepads(const Input& input) {
    constexpr std::array<std::pair<ImGuiKey, GamepadButton>, 6> kButtons{{
        {ImGuiKey_GamepadFaceDown, GamepadButton::South},
        {ImGuiKey_GamepadFaceRight, GamepadButton::East},
        {ImGuiKey_GamepadDpadUp, GamepadButton::DpadUp},
        {ImGuiKey_GamepadDpadDown, GamepadButton::DpadDown},
        {ImGuiKey_GamepadDpadLeft, GamepadButton::DpadLeft},
        {ImGuiKey_GamepadDpadRight, GamepadButton::DpadRight},
    }};
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigNavEscapeClearFocusItem = false; // Esc não tira a escolha da tela
    if (input.gamepads.empty()) io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    else io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    for (const auto& [key, button] : kButtons)
        io.AddKeyEvent(key, std::ranges::any_of(input.gamepads, [&](const Gamepad& pad) { return pad.down(button); }));
}

constexpr ImGuiInputTextFlags kPasswordFlags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_Password;

// A escolha começa no próximo item. Sem mostrar, o primeiro aperto só revelaria o que está escolhido.
void focusHere() {
    ImGui::SetKeyboardFocusHere();
    ImGui::SetNavCursorVisible(true);
}

bool wideButton(const char* label) {
    return ImGui::Button(label, {-1, ImGui::GetFrameHeight() * 1.5f});
}

bool backButton() {
    return wideButton("Voltar") || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight);
}

} // namespace

std::optional<Match> StartMenu::draw(const Input& input, net::Seconds now) {
    sendGamepads(input);
    const ImGuiViewport& screen = *ImGui::GetMainViewport();
    const float scale = ImGui::GetStyle().FontScaleDpi;
    std::optional<Match> choice;
    ImGui::SetNextWindowPos(screen.GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({kWidth * scale, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8 * scale, 10 * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {24 * scale, 24 * scale});
    ImGui::Begin("início", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoDocking);
    ImGui::PopStyleVar();
    ImGui::PushFont(nullptr, 28);
    ImGui::TextWrapped("%s", game_.name.c_str());
    ImGui::PopFont();
    if (!problem_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, {1, 0.55f, 0.45f, 1});
        ImGui::TextWrapped("%s", problem_.c_str());
        ImGui::PopStyleColor();
    }
    switch (page_) {
    case Page::Start: choice = starting(input); break;
    case Page::Host: choice = hosting(); break;
    case Page::Join: choice = joining(now); break;
    }
    ImGui::End();
    ImGui::PopStyleVar();
    if (choice) {
        open(Page::Start);
        problem_.clear();
        changed_.reset();
    }
    return choice;
}

void StartMenu::explain(std::string reason, const std::optional<Match>& retry, Problem problem) {
    problem_ = std::move(reason);
    if (!retry) return;
    if (!retry->address.empty()) address_ = retry->address;
    changed_ = problem == Problem::WrongServer ? retry : std::nullopt;
    open(Page::Join);
    if (problem != Problem::Password) return;
    password_.clear();
    focusFirst_ = false;
    focusPassword_ = true;
}

void StartMenu::open(Page page) {
    page_ = page;
    focusFirst_ = true;
    search_.reset();
    searchStart_.reset();
}

std::optional<Match> StartMenu::starting(const Input& input) {
    std::optional<Match> choice;
    if (std::exchange(focusFirst_, false)) focusHere();
    if (wideButton("Jogar sozinho")) choice = Match{};
    if (wideButton("Abrir partida para outros")) {
        problem_.clear();
        open(Page::Host);
    }
    if (wideButton("Entrar em uma partida")) {
        problem_.clear();
        open(Page::Join);
        focusFirst_ = input.gamepads.empty(); // com controle, digitar não é o começo natural
    }
    if (wideButton("Sair")) quit_ = true;
    return choice;
}

std::optional<Match> StartMenu::hosting() {
    std::optional<Match> choice;
    ImGui::SeparatorText("Senha");
    ImGui::SetNextItemWidth(-1);
    bool start = ImGui::InputTextWithHint("##senha", "vazia: entra quem quiser", &password_, kPasswordFlags);
    if (std::exchange(focusFirst_, false)) focusHere();
    start |= wideButton("Abrir partida");
    if (start) choice = Match{.kind = Match::Kind::Host, .password = password_};
    if (backButton()) open(Page::Start);
    return choice;
}

std::optional<Match> StartMenu::joining(net::Seconds now) {
    std::optional<Match> choice;
    if (!searchStart_) {
        searchStart_ = now;
        try {
            search_.emplace(net::Address{net::kBroadcastIp, kDiscoveryPort}, discoveryHash(game_));
        } catch (const std::runtime_error& error) {
            problem_ = std::format("Busca na rede local indisponível: {}", error.what());
        }
    }
    if (changed_ && wideButton("Confiar no novo servidor e entrar")) {
        choice = changed_;
        choice->trustNew = true;
    }
    const auto enter = [&](const std::string& address) {
        choice = Match{.kind = Match::Kind::Join, .address = address, .password = password_};
    };
    ImGui::SeparatorText("Na rede local");
    if (search_) {
        search_->update(now);
        for (const net::FoundServer& found : search_->servers()) {
            const std::string address = found.address.text();
            const std::string label = std::format("{} - {} jogando###{}", found.name, found.players, address);
            if (wideButton(label.c_str())) enter(address);
            ImGui::SetItemTooltip("%s", address.c_str());
        }
        if (search_->servers().empty())
            ImGui::TextDisabled("%s", now - *searchStart_ < 4 ? "Procurando..." : "Nenhuma partida encontrada ainda");
    }
    ImGui::SeparatorText("Por endereço");
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Entrar").x - ImGui::GetStyle().FramePadding.x * 2 -
                            ImGui::GetStyle().ItemSpacing.x);
    if (std::exchange(focusFirst_, false)) ImGui::SetKeyboardFocusHere();
    bool submitted = ImGui::InputTextWithHint("##endereço", "192.168.0.5", &address_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    submitted |= ImGui::Button("Entrar");
    ImGui::SeparatorText("Senha");
    ImGui::SetNextItemWidth(-1);
    if (std::exchange(focusPassword_, false)) ImGui::SetKeyboardFocusHere();
    submitted |= ImGui::InputTextWithHint("##senha", "só se a partida tiver", &password_, kPasswordFlags);
    if (submitted && !address_.empty()) enter(address_);
    ImGui::Spacing();
    if (backButton()) open(Page::Start);
    return choice;
}

} // namespace eng
