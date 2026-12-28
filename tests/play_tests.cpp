#include "check.h"

#include <engine/core/file.h>
#include <play/preferences.h>

#include <input_filter.h>
#include <mouse_focus.h>

#include <filesystem>
#include <initializer_list>
#include <string_view>
#include <utility>

using namespace eng;

namespace {

Input inputWith(std::initializer_list<Key> keys) {
    Input input;
    for (const Key key : keys) input.keys[static_cast<size_t>(key)] = true;
    return input;
}

void menuKeys() {
    InputFilter filter;
    Input input = inputWith({Key::W, Key::Enter, Key::MouseRight});
    input.wheel = input.mouseX = 1;
    input.gamepads.push_back({});
    input.gamepads[0].buttons[static_cast<size_t>(GamepadButton::South)] = true;
    input.gamepads[0].left = {1, 0};
    CHECK(filter.apply(input, {}).down(Key::W) && filter.apply(input, {}).gamepads[0].down(GamepadButton::South));

    const Input blocked = filter.apply(input, {.screens = true});
    CHECK(!blocked.down(Key::W) && !blocked.down(Key::MouseRight) && blocked.wheel == 0 && blocked.mouseX == 0);
    CHECK(!blocked.gamepads[0].down(GamepadButton::South) && blocked.gamepads[0].left.x == 0);

    // O menu fechou com tudo ainda apertado: só vale depois de soltar.
    Input after = filter.apply(input, {});
    CHECK(!after.down(Key::Enter) && !after.gamepads[0].down(GamepadButton::South) && after.gamepads[0].left.x == 1);
    CHECK(filter.apply(inputWith({Key::W, Key::Space}), {}).down(Key::Space)); // tecla nova vale na hora
    CHECK(filter.apply(input, {}).down(Key::Enter) && !filter.apply(input, {}).down(Key::W));
}

void partialUse() {
    InputFilter filter;
    Input input = inputWith({Key::W, Key::MouseLeft});
    CHECK(filter.apply(input, {.keyboard = true}).down(Key::MouseLeft) && !filter.apply(input, {.keyboard = true}).down(Key::W));
    filter = {};
    CHECK(filter.apply(input, {.mouse = true}).down(Key::W) && !filter.apply(input, {.mouse = true}).down(Key::MouseLeft));
}

void preferences() {
    const std::filesystem::path file = std::filesystem::absolute("play_tests_preferences.json");
    std::filesystem::remove(file);
    CHECK(loadPreferences(file) == Preferences{});
    const Preferences chosen{.subtitles = false, .language = "en"};
    savePreferences(file, chosen);
    CHECK(loadPreferences(file) == chosen);
    writeTextFile(file, R"({"subtitles": 3})"); // estragado: valem as de partida
    CHECK(loadPreferences(file) == Preferences{});
    std::filesystem::remove(file);
    savePreferences({}, chosen);
    CHECK(loadPreferences({}) == Preferences{});
}

void choices() {
    const Computer computer{.suggested = Quality::Medium, .window = {1600, 900}, .room = {1920, 1050}};
    Preferences chosen;
    const auto value = [&](std::string_view name) { return preferenceValue(chosen, name, computer); };
    const auto step = [&](std::string_view name, int way) { return stepPreference(chosen, name, way, computer); };

    CHECK(step("volume", 1) && chosen.volume == 100 && step("volume", -1) && chosen.volume == 95); // para nos limites
    CHECK(setPreference(chosen, "volume", "40.0") && chosen.volume == 40 && value("volume") == Json(40.0));
    CHECK(setPreference(chosen, "brightness", "900") && chosen.brightness == 150);
    CHECK(!setPreference(chosen, "volume", "alto") && !setPreference(chosen, "volume", "") && chosen.volume == 40);
    CHECK(step("fullscreen", 1) && chosen.fullscreen && step("fullscreen", 1) && !chosen.fullscreen);
    CHECK(!setPreference(chosen, "fullscreen", "1") && !setPreference(chosen, "outra", "1") && !step("outra", 1) && value("outra") == Json());
    for (const std::string_view name : preferenceNames()) CHECK(!(value(name) == Json()));

    // O acabamento vem da qualidade até a pessoa trocá-lo, e trocar a qualidade desfaz a troca.
    CHECK(value("quality") == Json("auto") && value("ambientOcclusion") == Json(false) && value("bloom") == Json(true));
    CHECK(step("ambientOcclusion", 1) && step("bloom", 1) && value("ambientOcclusion") == Json(true) && value("bloom") == Json(false));
    GraphicsOptions options = graphicsOptions(chosen, computer.suggested);
    CHECK(options.ambientOcclusion && !options.bloom && options.brightness == 1.5f && options.shadowResolution == graphicsOptions(Quality::Medium).shadowResolution);
    CHECK(step("quality", -1) && chosen.quality == "high" && value("bloom") == Json(true) && !chosen.bloom);
    CHECK(step("quality", 1) && chosen.quality == "auto" && step("quality", 1) && chosen.quality == "low" && value("reflections") == Json(false));
    CHECK(step("reflections", 1) && graphicsOptions(chosen, computer.suggested).reflections > 0);
    CHECK(!setPreference(chosen, "quality", "ultra") && chosen.quality == "low" && chosen.reflections);

    // Só os tamanhos que cabem, a partir do que a janela tem.
    CHECK(value("window") == Json("1600 x 900"));
    CHECK(step("window", 1) && chosen.window == Extent2D(1280, 720)); // 1920 x 1080 não cabe: volta ao começo
    CHECK(step("window", -1) && chosen.window == Extent2D(1366, 768));
    CHECK(setPreference(chosen, "window", "1000x700") && chosen.window == Extent2D(1000, 700));
    CHECK(!setPreference(chosen, "window", "10x10") && !setPreference(chosen, "window", "1000"));

    const std::filesystem::path file = std::filesystem::absolute("play_tests_choices.json");
    savePreferences(file, chosen);
    CHECK(loadPreferences(file) == chosen);
    writeTextFile(file, R"({"subtitles": false, "language": "en"})"); // de uma versão anterior: o que falta fica como de partida
    CHECK(loadPreferences(file) == (Preferences{.subtitles = false, .language = "en"}));
    std::filesystem::remove(file);
}

void mouseFocus() {
    MouseFocus focus;
    const MouseFocus::Now playing{.wanted = true};
    const auto update = [&](std::initializer_list<Key> keys, MouseFocus::Now now) {
        Input input = inputWith(keys);
        const bool captured = focus.update(input, now);
        return std::pair(captured, input.down(Key::MouseLeft));
    };
    const std::pair playingFree(true, false), loose(false, false);
    CHECK(update({}, playing) == playingFree);
    CHECK(update({Key::Escape}, playing) == loose && update({Key::Escape}, playing) == loose && update({}, playing) == loose);
    CHECK(update({Key::MouseLeft}, {.wanted = true, .hovered = true}) == std::pair(false, true)); // um botão da tela
    CHECK(update({}, playing) == loose);
    CHECK(update({Key::MouseLeft}, playing) == playingFree && update({Key::MouseLeft}, playing) == playingFree); // o clique some
    CHECK(update({}, playing) == playingFree && update({Key::MouseLeft}, playing) == std::pair(true, true));     // este já é do jogo
    CHECK(update({Key::Escape}, playing) == loose && update({}, playing) == loose && update({Key::Escape}, playing) == playingFree);

    // Um menu do jogo, aberto e fechado com Esc.
    CHECK(update({}, playing) == playingFree && update({Key::Escape}, playing) == loose);
    CHECK(update({}, {.wanted = true, .modal = true}) == loose && update({Key::Escape}, {.wanted = true, .modal = true}) == loose);
    CHECK(update({Key::Escape}, playing) == playingFree && update({}, playing) == playingFree);

    CHECK(update({Key::Escape}, {.wanted = true, .typing = true}) == playingFree); // Esc é do campo de texto
    update({}, playing);
    const MouseFocus::Now owned{.wanted = true, .escapes = true}; // o jogo fecha um mapa com Esc: a câmera continua com o mouse
    CHECK(update({Key::Escape}, owned) == playingFree && update({}, owned) == playingFree);
    CHECK(update({Key::Escape}, {.wanted = true, .modal = true, .escapes = true}) == loose && update({}, owned) == playingFree);
    update({}, playing);
    CHECK(update({Key::MouseLeft}, {}) == std::pair(false, true)); // câmera que não usa o mouse
}

} // namespace

int main() {
    menuKeys();
    partialUse();
    mouseFocus();
    preferences();
    choices();
    return testResult();
}
