#include <play/play_view.h>

#include "fly_camera.h"
#include "input_filter.h"
#include "mouse_focus.h"
#include "rig_camera.h"

#include <engine/core/file.h>
#include <engine/core/fixed_step.h>
#include <engine/core/log.h>
#include <engine/gui/library.h>
#include <engine/gui_view/gui_view.h>
#include <engine/platform/filesystem.h>
#include <engine/scene_audio/scene_audio.h>
#include <engine/scene_video/scene_video.h>
#include <engine/subtitles/library.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr float kFadeSeconds = 0.35f; // para a cena aparecer

Json loadInput(const std::filesystem::path& file) {
    try {
        return Json::parse(readTextFile(file));
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::format("{}: {}", toUtf8(file), error.what()));
    }
}

} // namespace

struct PlayView::Impl {
    Impl(const Game& game, net::PacketIo& io, const net::Address& server, net::Seconds now, rhi::Device& device,
         bool sound, const JoinOptions& options, const Preferences& preferences)
        : actions(loadInput(game.root / "input.json")), session(game, io, server, now, options), audio(openAudio(game.root / "assets", sound)),
          sceneVideo(device, audio.get(), game.root / "assets"), library(game.root / "ui"), screens(device, audio.get(), game.root / "assets"),
          chosen(preferences), subtitles(game.root / "assets"), variedSounds(game.variedSounds), last(now) {
        if (audio) sceneAudio.emplace(*audio);
        computer.suggested = suggestedQuality(device);
        subtitles.setLanguage(chosen.language.empty() ? systemLanguage() : chosen.language);
        applyPreferences();
        session.setLocalValue("@device", this->device);
        session.setLocalValue("@hint", hint);
    }
    static std::unique_ptr<Audio> openAudio(const std::filesystem::path& assets, bool sound) {
        return sound ? std::make_unique<Audio>(assets, Audio::Output::Device) : nullptr;
    }

    InputMap actions;
    InputMap keys{actions}; // o mesmo, também com uma tela aberta
    ClientSession session;
    std::unique_ptr<Audio> audio; // vazio = sem som
    std::optional<SceneAudio> sceneAudio;
    SceneVideo sceneVideo;
    std::minstd_rand variation;
    float music = 1; // quanto se ouve dela agora: ver GuiScreen::music
    float musicVolume = 1; // o que a pessoa escolheu

    GuiLibrary library;
    GuiView screens;
    InputFilter filter;
    MouseFocus mouse;
    Input raw; // com o que as telas usam
    bool quit = false;
    std::optional<Match> match; // PlayView::takeMatch
    bool searching = false;
    std::string hint; // a do botão escolhido

    struct Speech { // um som com legendas
        const std::vector<Subtitle>* lines = nullptr;
        net::Seconds start = 0;
    };
    std::string device = "keyboard"; // o que a pessoa está usando agora
    Preferences chosen;
    Computer computer;
    SubtitleLibrary subtitles;
    std::vector<Speech> speeches;

    RigCamera rigCamera;
    CameraRig lastRig; // vale também enquanto troca de cena
    float darkness = 1; // cobre a imagem até a pessoa estar na cena
    std::optional<FlyCamera> flying;
    PlayerInput input;
    float heading = 0; // para onde é a frente do direcional
    Vec3 stood;         // de onde a pessoa saiu por último, e há quanto tempo está ali
    float standing = 0; // em segundos
    uint32_t held = 0;
    float aspect = 16.0f / 9;
    bool loading = false; // ver PlayView::showVideos
    FixedStep steps{kTickRate};
    bool variedSounds;
    net::Seconds last;
    net::Seconds libraryChecked = -1;

    const Camera& camera() const { return flying ? flying->camera() : rigCamera.camera(); }

    const CameraRig& rig() {
        if (const CameraRig* found = session.world().find<CameraRig>(session.player())) lastRig = *found;
        return lastRig;
    }

    void readMove(float seconds) {
        if (session.seated()) { // lados e gás, sem depender da câmera
            const Stick drive = actions.hasStick("drive") ? actions.stick("drive")
                                : actions.hasStick("move") ? actions.stick("move") : Stick{};
            input.x = drive.x;
            input.z = drive.y;
            held = actions.downMask();
            input.actions |= held;
            return;
        }
        Stick move = actions.hasStick("move") ? actions.stick("move") : Stick{};
        const Character* self = session.world().alive(session.player()) ? session.world().find<Character>(session.player()) : nullptr;
        if (self && self->steer) { // giro e frente, sem depender da câmera
            input.x = move.x;
            input.z = move.y;
            held = actions.downMask();
            input.actions |= held;
            return;
        }
        if (const float most = std::max(std::abs(move.x), std::abs(move.y)); self && self->flat && most > 0) // para cima e para o lado não anda mais devagar
            move = {move.x * std::hypot(move.x, move.y) / most, 0};
        // Quando uma câmera fixa troca com a pessoa andando, a direção continua a mesma até ela soltar o comando ou ficar parada, como
        // enquanto uma porta abre.
        constexpr float kStep = 0.08f, kRest = 0.25f; // metros e segundos
        const Transform* at = self ? session.world().find<Transform>(session.player()) : nullptr;
        standing += seconds;
        if (at && length(at->position - stood) > kStep) stood = at->position, standing = 0;
        if (lastRig.mode != StringId("fixed") || (move.x == 0 && move.y == 0) || standing > kRest) heading = rigCamera.heading();
        const float s = std::sin(heading);
        const float c = std::cos(heading);
        input.x = move.x * c - move.y * s;
        input.z = -move.x * s - move.y * c;
        held = actions.downMask();
        input.actions |= held; // um toque entre dois passos não se perde
    }
    PlayerInput takeInput() {
        const PlayerInput result = input;
        input.actions = held;
        return result;
    }
    Entity vehicle() {
        const Seated* seated = session.world().find<Seated>(session.player());
        return seated ? seated->carrier : Entity{};
    }
    PlayerView playerView(bool captured) const {
        const Camera& from = rigCamera.camera();
        if (from.isFlat()) { // logo à frente do lugar apontado, e não a quilômetros dele
            constexpr float kFront = 50;
            const Vec3 ray = captured ? from.forward() : from.ray(raw.cursorX * 2 - 1, 1 - raw.cursorY * 2, aspect);
            return {from.forward(), from.position + ray * (from.focus - kFront), ray, loading};
        }
        return {from.forward(), from.position,
                captured ? from.forward() : from.ray(raw.cursorX * 2 - 1, 1 - raw.cursorY * 2, aspect), loading};
    }

    void applyPreferences() {
        if (audio) { // o ouvido percebe a metade da altura em cerca de um quarto da força
            const auto force = [](int percent) { return static_cast<float>(percent * percent) / 10'000; };
            audio->setVolume(VolumeGroup::Master, force(chosen.volume));
            audio->setVolume(VolumeGroup::Effects, force(chosen.effects));
            audio->setVolume(VolumeGroup::Voices, force(chosen.voices));
            musicVolume = force(chosen.music);
        }
        for (const std::string_view name : preferenceNames()) session.setLocalValue("@" + std::string(name), preferenceValue(chosen, name, computer));
        session.setLocalValue("@language", subtitles.language());
    }
    void setLanguage(std::string_view language) {
        speeches.clear(); // apontam para as legendas do outro idioma
        chosen.language = language;
        subtitles.setLanguage(chosen.language.empty() ? systemLanguage() : chosen.language);
    }
    void watchWindow(const Window& window) {
        if (window.size().empty() || window.size() == computer.window) return;
        computer.window = window.size();
        session.setLocalValue("@window", preferenceValue(chosen, "window", computer));
    }
    // Para as telas mostrarem as teclas ou os botões certos.
    void watchDevice() {
        const auto busy = [](const Gamepad& pad) {
            constexpr float kMoved = 0.3f;
            return std::ranges::any_of(pad.buttons, std::identity{}) || pad.leftTrigger > kMoved || pad.rightTrigger > kMoved ||
                   std::hypot(pad.left.x, pad.left.y) > kMoved || std::hypot(pad.right.x, pad.right.y) > kMoved;
        };
        const auto pad = std::ranges::find_if(raw.gamepads, busy);
        std::string now = device;
        if (pad != raw.gamepads.end())
            now = pad->type == GamepadType::PlayStation4 || pad->type == GamepadType::PlayStation5 ? "playstation" : pad->type == GamepadType::Nintendo ? "nintendo" : "xbox";
        else if (std::ranges::any_of(raw.keys, std::identity{}) || std::abs(raw.mouseX) + std::abs(raw.mouseY) > 4)
            now = "keyboard";
        if (now == device) return;
        device = now;
        session.setLocalValue("@device", this->device);
    }
    // Cliques que não passam pelo servidor.
    bool handled(const GuiClick& click) {
        if (!click.action.starts_with('@')) return false;
        const auto cut = [](std::string_view text) { // no primeiro espaço
            const size_t space = text.find(' ');
            return space == std::string_view::npos ? std::pair(text, std::string_view()) : std::pair(text.substr(0, space), text.substr(space + 1));
        };
        const auto [verb, rest] = cut(click.action);
        const auto written = [&](const char* field) { // em um campo da tela
            const Json* text = click.fields.find(field);
            return text && text->type() == Json::Type::String ? text->string() : std::string();
        };
        bool known = true;
        if (verb == "@quit") quit = true;
        else if (verb == "@leave") match = Match{};
        else if (verb == "@host") match = Match{.kind = Match::Kind::Host, .password = written("password"), .scene = std::string(rest)};
        else if (verb == "@join" || verb == "@trust") {
            match = Match{.kind = Match::Kind::Join, .address = rest.empty() ? written("address") : std::string(rest),
                          .password = written("password"), .trustNew = verb == "@trust"};
            if (match->address.empty()) match.reset(); // ainda não escreveu nada
        }
        else if (verb == "@language") setLanguage(rest);
        else if (verb == "@subtitles") known = stepPreference(chosen, "subtitles", 1, computer);
        else if (verb == "@next" || verb == "@previous") known = stepPreference(chosen, rest, verb == "@next" ? 1 : -1, computer);
        else if (verb == "@set") {
            const auto [name, value] = cut(rest);
            const Json* slid = click.fields.find(std::string(name)); // de um controle deslizante com o nome dela
            known = setPreference(chosen, name, value.empty() && slid && slid->type() == Json::Type::Number ? std::format("{}", slid->number()) : std::string(value));
        } else return false;
        if (!known) log::warn("Tela \"{}\": \"{}\" não é uma preferência que se possa mudar assim", click.screen, click.action);
        applyPreferences();
        return true;
    }
    std::vector<std::string> subtitlesNow() {
        std::vector<std::string> texts;
        if (!chosen.subtitles) return texts;
        const auto add = [&](const std::vector<Subtitle>* lines, double time) {
            if (!lines) return;
            for (const Subtitle& line : *lines)
                if (line.start <= time && time < line.end && std::ranges::find(texts, line.text) == texts.end()) texts.push_back(line.text);
        };
        const auto addVideo = [&](const VideoPlayer& player) {
            if (player.texture() && !player.ended()) add(subtitles.of(player.asset()), player.time());
        };
        for (const SceneVideo::Shown& shown : sceneVideo.shown()) addVideo(*shown.player);
        for (const Speech& speech : speeches) add(speech.lines, last - speech.start);
        for (const VideoPlayer* player : screens.videos()) addVideo(*player);
        return texts;
    }

    void playSounds(net::Seconds now, double elapsed) {
        const Vec3 listener = flying ? camera().position : rigCamera.listener();
        sceneVideo.update(session.world(), listener, elapsed);
        std::erase_if(speeches, [&](const Speech& speech) { return now - speech.start >= speech.lines->back().end; });
        if (audio) {
            sceneAudio->update(session.world(), session.settings(), listener, camera().forward());
            const bool covered = std::ranges::any_of(screens.videos(), [](const VideoPlayer* player) { return player->hasSound() && !player->ended(); });
            constexpr float kMusicRate = 9; // por segundo: abaixa e volta aos poucos
            music += (screens.music() - music) * static_cast<float>(1 - std::exp(-kMusicRate * elapsed));
            audio->setVolume(VolumeGroup::Music, covered ? 0.0f : music * musicVolume); // o vídeo de uma tela tem a própria trilha
        }
        for (const SoundEvent& sound : session.takeSounds()) {
            const std::vector<Subtitle>* lines = subtitles.of(sound.asset.text());
            SoundOptions options{.volume = sound.volume, .group = lines ? VolumeGroup::Voices : VolumeGroup::Effects};
            if (sound.placed) options.position = sound.position;
            if (lines && (!sound.placed || length(sound.position - listener) < options.distance)) speeches.push_back({lines, now});
            if (!lines && variedSounds) options.pitch = 0.94f + 0.12f * static_cast<float>(variation() % 1000) / 1000; // não soa repetido; falas, sem mudar
            if (audio) audio->play(sound.asset, options);
        }
    }
};

PlayView::PlayView(const Game& game, net::PacketIo& io, const net::Address& server, net::Seconds now, rhi::Device& device,
                   bool sound, const JoinOptions& options, const Preferences& preferences)
    : impl_(std::make_unique<Impl>(game, io, server, now, device, sound, options, preferences)) {}
PlayView::~PlayView() = default;

void PlayView::update(Window& window, const Input* input, net::Seconds now) {
    Impl& self = *impl_;
    const net::Seconds elapsed = std::max(now - self.last, 0.0);
    self.last = now;
    const auto seconds = static_cast<float>(std::min(elapsed, 0.1));
    const uint32_t due =
        self.steps.advance(std::chrono::duration_cast<FixedStep::Duration>(std::chrono::duration<double>(elapsed)));
    if (now - self.libraryChecked >= 1) {
        self.libraryChecked = now;
        self.library.refresh();
        self.computer.room = window.room();
    }
    self.watchWindow(window);

    const GuiView& screens = self.screens;
    self.raw = input ? *input : Input{};
    self.keys.update(self.raw);
    self.watchDevice();
    const CameraRig& rig = self.rig();
    const bool looks = rig.captureMouse && rig.mode != StringId("flat") && (rig.turn || rig.behind || rig.mode == StringId("fixed"));
    if (!input) self.mouse.reset();
    const bool captured = self.mouse.update(self.raw, {.wanted = input && !self.flying && looks, .modal = screens.modal(),
                                                       .typing = screens.typing(), .hovered = screens.hovered(),
                                                       .escapes = self.actions.uses(Key::Escape)});
    const Input mine = self.filter.apply(
        self.raw, {.screens = screens.modal(), .keyboard = screens.typing(), .mouse = screens.hovered()});
    self.actions.update(mine);
    if (self.flying) self.flying->update(window, mine, self.actions, seconds);
    else self.rigCamera.update(window, mine, self.actions, rig, captured, seconds, self.session.world(), self.vehicle(),
                               {.mouse = static_cast<float>(self.chosen.mouse) / 100, .inverted = self.chosen.invertLook});
    self.readMove(seconds);

    ClientSession& session = self.session;
    session.receive(now);
    for (uint32_t i = 0; i < due; ++i) session.step(self.takeInput(), self.playerView(window.mouseCaptured()));
    session.flush(now);
    session.present(now, static_cast<float>(self.steps.alpha()));
    self.darkness = session.joined() || self.flying ? std::max(self.darkness - seconds / kFadeSeconds, 0.0f) : 1;
    self.rigCamera.place(self.rig(), session.world(), session.player(), session.physics(), self.vehicle(), self.aspect);
    self.playSounds(now, elapsed);
}

void PlayView::drawScreens(ImVec2 corner, ImVec2 size, const GuiView::Shift& shift) {
    if (size.x < 1 || size.y < 1) return;
    Impl& self = *impl_;
    self.aspect = size.x / size.y;
    self.screens.drawLabels(self.session.world(), self.camera(), hidden(), corner, size, shift);
    if (self.darkness > 0)
        ImGui::GetWindowDrawList()->AddRectFilled(corner, {corner.x + size.x, corner.y + size.y},
                                                  ImGui::GetColorU32({0, 0, 0, self.darkness}));
    const GuiView::Commands commands{.pressed = [&](const std::string& action) { return self.keys.has(action) && self.keys.pressed(action); },
                                     .move = self.keys.hasStick("move") ? self.keys.stick("move") : Stick{}};
    for (const GuiClick& click : self.screens.draw(self.library, self.session.gui(), self.raw, corner, size, commands)) {
        if (!self.handled(click)) self.session.click(click);
    }
    self.searching = std::ranges::any_of(self.library.screens(), [&](const GuiScreen& screen) {
        return self.session.gui().shown(screen) && showsList(screen, "@matches");
    });
    if (self.hint != self.screens.hint()) {
        self.hint = self.screens.hint();
        self.session.setLocalValue("@hint", self.hint);
    }
    GuiView::drawSubtitles(self.subtitlesNow(), corner, size);
}

void PlayView::showVideos(rhi::CommandList& commands, SceneRenderer& renderer) {
    impl_->screens.upload(commands);
    impl_->sceneVideo.upload(commands);
    std::vector<SceneRenderer::Screen> screens;
    for (const SceneVideo::Shown& shown : impl_->sceneVideo.shown())
        if (shown.player->texture()) screens.push_back({shown.entity, shown.player->texture()});
    renderer.setScreens(std::move(screens));
    impl_->loading = renderer.loading() > 0;
}

void PlayView::fly(const Camera& start) { impl_->flying.emplace(start); }
const Camera& PlayView::camera() const { return impl_->camera(); }
bool PlayView::quitRequested() const { return impl_->quit; }
std::optional<Match> PlayView::takeMatch() { return std::exchange(impl_->match, std::nullopt); }
bool PlayView::searching() const { return impl_->searching; }
Entity PlayView::hidden() const {
    const CameraRig rig = impl_->rig();
    return !impl_->flying && rig.mode == StringId("first") && rig.target.empty() ? impl_->session.player() : Entity{};
}
const Preferences& PlayView::preferences() const { return impl_->chosen; }
void PlayView::nextPreference(std::string_view name) {
    if (stepPreference(impl_->chosen, name, 1, impl_->computer)) impl_->applyPreferences();
}
ClientSession& PlayView::session() { return impl_->session; }
const InputMap& PlayView::actions() const { return impl_->actions; }

} // namespace eng
