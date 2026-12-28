#include "start_menu.h"

#include <engine/core/cli.h>
#include <engine/core/file.h>
#include <engine/core/log.h>
#include <engine/platform/filesystem.h>
#include <engine/platform/image.h>
#include <engine/platform/window.h>
#include <engine/rhi/vulkan/vulkan_device.h>
#include <engine/scene_renderer/scene_renderer.h>
#include <engine/ui/ui.h>
#include <play/play_view.h>
#include <play/ropes.h>
#include <session/host.h>
#include <session/trust.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <locale>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

using namespace eng;

namespace {

#ifdef NDEBUG
constexpr bool kDebugBuild = false;
#else
constexpr bool kDebugBuild = true;
#endif

constexpr const char* kHelp = R"(Uso: client [opções]
Sem opções, joga sozinho; um jogo exportado abre a tela inicial.
  --menu             abre a tela inicial
  --host             joga e abre a partida para a rede
  --scene CENA       sozinho ou com --host, começa nesta cena de scenes/ (padrão: a do jogo)
  --lan              entra na primeira partida achada na rede local
  --join ENDEREÇO    entra em uma partida (192.168.0.5, 192.168.0.5:27600 ou nome)
  --password TEXTO   com --host, exige esta senha; com --join ou --lan, usa esta senha
  --trust-new-server com --join, aceita que o servidor não é mais o mesmo de antes
  --port N           porta de --host (padrão 27600)
  --this-computer    ao abrir uma partida, só aceita jogadores deste computador; e só procura nele
  --game PASTA       pasta do jogo (padrão games/demo)
  --saves PASTA      onde fica o progresso (padrão: a pasta de dados da pessoa)
  --no-save          não lê nem grava progresso
  --fly              câmera livre, sem controlar o personagem
  --camera X,Y,Z,GIRO,ALTURA   idem, começando deste lugar (ângulos em graus)
  --blocks N         acrescenta N blocos, para medir desempenho
  --lamps N          acrescenta N lâmpadas, idem
  --particles N      acrescenta N fontes de partículas, idem
  --characters N     acrescenta N personagens animados, idem
  --quality NÍVEL    auto, low, medium ou high (padrão: o que a pessoa escolheu; auto = conforme a placa de vídeo)
  --frames N         encerra após N quadros
  --mute             sem som
  --background       para provas: a janela fica fora da tela, sem pedir o foco nem prender o mouse
  --size LxA         tamanho da janela, como 1920x1080
  --language CÓDIGO  idioma das legendas, como pt (padrão: o do sistema)
  --no-vsync         não limita o FPS ao monitor
  --validation       liga a validação gráfica também em release
F11 troca entre janela e tela cheia.)";

net::Seconds secondsNow() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// "192.168.0.5", com a porta só se não for a de sempre.
std::string brief(const net::Address& address) {
    std::string text = address.text();
    if (address.port == kGamePort) text.resize(text.find(':'));
    return text;
}

// As partidas da rede local, para as telas do jogo que mostram a lista "@matches".
class MatchList {
public:
    MatchList(const Game& game, net::Address target) : target_(target), hash_(discoveryHash(game)) {}

    // wanted: há uma tela que a mostra. Devolve a lista quando ela muda.
    std::optional<Json> update(bool wanted, net::Seconds now) {
        Json list = Json::array();
        try {
            if (!wanted) search_.reset();
            else if (!search_) search_.emplace(target_, hash_);
            if (search_) search_->update(now);
        } catch (const std::runtime_error& error) {
            if (!std::exchange(failed_, true)) log::warn("Busca na rede local indisponível: {}", error.what());
        }
        if (search_)
            for (const net::FoundServer& found : search_->servers()) {
                Json one = Json::object();
                one.set("name", found.name);
                one.set("players", found.players);
                one.set("address", brief(found.address));
                list.push(std::move(one));
            }
        if (list == shown_) return std::nullopt;
        shown_ = list;
        return list;
    }

private:
    net::Address target_;
    uint64_t hash_;
    std::optional<net::DiscoveryClient> search_;
    Json shown_;
    bool failed_ = false;
};

net::Address findOnLan(const Game& game) {
    constexpr net::Seconds kPatience = 4;
    log::info("Procurando partidas na rede local...");
    net::DiscoveryClient search({net::kBroadcastIp, kDiscoveryPort}, discoveryHash(game));
    for (const net::Seconds start = secondsNow(); secondsNow() - start < kPatience;) {
        search.update(secondsNow());
        if (!search.servers().empty()) {
            const net::FoundServer& found = search.servers().front();
            log::info("Encontrada: {} em {} ({} jogadores)", found.name, found.address.text(), found.players);
            return found.address;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    throw std::runtime_error("nenhuma partida encontrada na rede local");
}

// Só neste computador; não fazem parte da partida.
void addBlocks(World& world, uint64_t count) {
    std::mt19937 random(7);
    // Conta própria: as distribuições da biblioteca padrão variam entre compiladores.
    const auto between = [&](float low, float high) {
        return low + (high - low) * (static_cast<float>(random() >> 8) / 16777216.0f);
    };
    const float spread = std::max(100.0f, 2.2f * std::sqrt(static_cast<float>(count)));
    for (uint64_t i = 0; i < count; ++i) {
        const Vec3 scale{between(0.8f, 3), between(0.8f, 5), between(0.8f, 3)};
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = {between(-spread, spread), scale.y * 0.5f, between(-spread, spread)},
                                      .rotation = axisAngle({0, 1, 0}, between(0, 1.5f)),
                                      .scale = scale});
        world.add<Model>(entity, {StringId("cube"), Color8::fromPacked(static_cast<uint32_t>(random()) | 0xFF000000u), {}});
    }
}

void addLamps(World& world, uint64_t count) {
    std::mt19937 random(11);
    const auto between = [&](float low, float high) {
        return low + (high - low) * (static_cast<float>(random() >> 8) / 16777216.0f);
    };
    for (uint64_t i = 0; i < count; ++i) {
        const Entity entity = world.create();
        world.add<Transform>(entity, {.position = {between(-90, 90), between(0.5f, 4), between(-90, 90)}});
        world.add<Light>(entity, {.color = Color8::fromPacked(static_cast<uint32_t>(random()) | 0xFF000000u),
                                  .intensity = 5,
                                  .range = between(5, 12)});
    }
}

void addParticles(World& world, uint64_t count) {
    std::mt19937 random(13);
    const auto between = [&](float low, float high) {
        return low + (high - low) * (static_cast<float>(random() >> 8) / 16777216.0f);
    };
    for (uint64_t i = 0; i < count; ++i) {
        const Entity entity = world.create();
        const float x = between(-60, 60), z = between(-60, 60);
        world.add<Transform>(entity, {.position = {x, 0.2f, z}});
        Particles particles{.rate = 100, .life = 2, .endSize = 0.6f, .opacity = 0.5f}; // fumaça
        if (i % 2 == 0) particles.glow = 2;
        world.add<Particles>(entity, particles);
    }
}

void addCharacters(World& world, uint64_t count) {
    const auto side = static_cast<uint64_t>(std::ceil(std::sqrt(static_cast<double>(count))));
    for (uint64_t i = 0; i < count; ++i) {
        const Entity entity = world.create();
        const auto at = [&](uint64_t place) { return (static_cast<float>(place) - static_cast<float>(side) / 2) * 2; };
        world.add<Transform>(entity, {.position = {at(i % side), 0, 60 + at(i / side)}});
        world.add<Model>(entity, {.asset = StringId("models/person.glb"),
                                  .color = Color8::fromPacked(static_cast<uint32_t>(i * 2654435761u) | 0xFF000000u)});
        constexpr const char* kClips[] = {"Idle", "Walk", "Run", "Wave", "Dance"};
        world.add<Animation>(entity, {.clip = StringId(kClips[i % 5]), .speed = 0.8f + 0.05f * static_cast<float>(i % 9)});
    }
}

Camera parseCamera(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic()); // ponto decimal em qualquer idioma
    std::array<float, 5> values{};
    for (size_t i = 0; i < values.size(); ++i) {
        char comma = ',';
        if (i > 0) in >> comma;
        if (!(in >> values[i]) || comma != ',') throw std::invalid_argument("--camera deve ser X,Y,Z,GIRO,ALTURA");
    }
    return {.position = {values[0], values[1], values[2]}, .yaw = radians(values[3]), .pitch = radians(values[4])};
}

// As guardadas, com o que veio na linha de comando.
Preferences startingPreferences(cli::Args args, const std::filesystem::path& file) {
    Preferences result = loadPreferences(file);
    if (const auto language = cli::text(args, "--language")) result.language = *language;
    if (cli::hasFlag(args, "--no-vsync")) result.vsync = false;
    if (const auto quality = cli::text(args, "--quality"); quality && !setPreference(result, "quality", *quality))
        throw std::invalid_argument("--quality deve ser auto, low, medium ou high");
    return result;
}

// Uma janela do ImGui invisível, do tamanho da janela do programa, para as telas do jogo. notice: no meio, enquanto não há jogo para mostrar.
void drawScreens(PlayView& view, const SceneAnimation& animation, const std::string& notice) {
    const ImGuiViewport& area = *ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(area.Pos);
    ImGui::SetNextWindowSize(area.Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("jogo", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
    ImGui::PopStyleVar(2);
    view.drawScreens(area.Pos, area.Size, [&](Entity entity) { return animation.shiftOf(entity); });
    if (!notice.empty()) {
        ImGui::PushFont(nullptr, 22);
        const ImVec2 size = ImGui::CalcTextSize(notice.c_str());
        ImGui::SetCursorScreenPos({area.GetCenter().x - size.x / 2, area.GetCenter().y - size.y / 2});
        ImGui::TextUnformatted(notice.c_str());
        ImGui::PopFont();
    }
    ImGui::End();
}

// Vibra e muda a luz de todos, para conferir os controles.
void testGamepads(Window& window) {
    for (const Gamepad& gamepad : window.input().gamepads) {
        window.rumble(gamepad.id, 0.6f, 0.6f, 0.25f);
        window.setGamepadLight(gamepad.id, 0, 120, 255);
    }
}

// O jogo exportado fica em "game", ao lado do programa, ou na mesma pasta que ele.
std::filesystem::path exportedGame() {
    const std::filesystem::path beside = executableDir();
    return std::filesystem::exists(beside / "game.json") ? beside : beside / "game";
}
bool exported() { return std::filesystem::exists(exportedGame() / "game.json"); }

// Sem console, as mensagens vão para um arquivo na pasta da pessoa.
void logToFile(const std::filesystem::path& file) {
    const auto out = std::make_shared<std::ofstream>(file, std::ios::binary);
    log::setListener([out](log::Level level, std::string_view message) {
        *out << (level >= log::Level::Error ? "ERRO  " : level == log::Level::Warn ? "AVISO " : "") << message << '\n' << std::flush;
    });
}

struct Options {
    cli::Args args;
    HostConfig host;
    std::optional<crypto::KeyPair> identity;
    std::filesystem::path knownServers;
    std::filesystem::path preferences; // vazio = não guarda
    uint64_t maxFrames = 0;
    bool sound = true;
    bool numbers = true; // FPS e outros no título
};

struct Screen {
    Window& window;
    rhi::Device& device;
    Ui& ui;
    Extent2D size;
    Preferences preferences;
    std::filesystem::path preferencesFile; // vazio = não guarda
    std::optional<net::Seconds> changed;   // quando mudaram; vazio = já guardadas
    bool switching = false;                // F11 está apertado

    // As da janela valem aqui; as da imagem, em renderer, se houver um.
    void apply(const Preferences& wanted, SceneRenderer* renderer) {
        const Preferences before = std::exchange(preferences, wanted);
        if (wanted.fullscreen != before.fullscreen) window.setFullscreen(wanted.fullscreen);
        if (wanted.window != before.window || (before.fullscreen && !wanted.fullscreen)) window.resize(wanted.window);
        if (wanted.vsync != before.vsync) device.setVsync(wanted.vsync);
        if (renderer) renderer->setOptions(graphicsOptions(wanted, suggestedQuality(device)));
        changed = secondsNow();
    }
    void save(bool now = false) {
        constexpr net::Seconds kPatience = 1; // enquanto um volume é arrastado, não grava a cada passo
        if (!changed || (!now && secondsNow() - *changed < kPatience)) return;
        savePreferences(preferencesFile, preferences);
        changed.reset();
    }
    bool switched() { // F11 acabou de ser apertado
        const bool before = std::exchange(switching, window.input().down(Key::F11));
        return switching && !before;
    }

    // false se minimizada: não há o que desenhar.
    bool ready() {
        if (window.size().empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return false;
        }
        if (window.size() != size) {
            size = window.size();
            device.resize(size);
        }
        return true;
    }
};

// Como uma partida terminou. Sem nada, a pessoa saiu do jogo.
struct Ending {
    std::optional<Match> next; // a que a pessoa pediu em uma tela do jogo
    bool gaveUp = false;       // cansou de esperar o servidor
    std::string reason;        // por que a conexão acabou antes
    net::Client::Problem problem = net::Client::Problem::None;
};

// O que as telas do jogo leem em {@match.kind} e nos outros: que partida é esta e por que a anterior não deu certo.
Json describe(const Match& match, const Ending& before, const std::string& tried) {
    Json all = Json::object();
    all.set("kind", match.kind == Match::Kind::Host ? "host" : match.kind == Match::Kind::Join ? "guest" : "alone");
    all.set("problem", before.reason);
    all.set("changed", before.problem == net::Client::Problem::WrongServer);
    all.set("tried", tried);
    return all;
}

// Uma imagem preta, enquanto a partida seguinte é montada.
void blackOut(Screen& screen) {
    if (!screen.ready()) return;
    screen.ui.begin();
    screen.ui.end();
    if (rhi::CommandList* commands = screen.device.beginFrame()) {
        screen.ui.draw(*commands, {0, 0, 0, 1});
        screen.device.endFrame();
    }
}

// Uma partida, até a pessoa sair, pedir outra ou a conexão terminar.
Ending play(Screen& screen, const Game& game, const Match& match, const Options& options, Json status) {
    std::optional<Host> host;
    std::optional<net::UdpSocket> socket;
    net::PacketIo* io = nullptr;
    net::Address server = net::LoopbackIo::kPeer;
    const KnownServers known(options.knownServers);
    std::optional<ServerPlace> place;
    JoinOptions join{.identity = options.identity};
    if (match.kind == Match::Kind::Join) {
        place = match.address.empty() ? ServerPlace{.address = findOnLan(game)} : known.find(match.address);
        if (match.trustNew && !place->pinned) {
            known.forget(*place);
            place->expected.clear();
        }
        server = place->address;
        join.password = match.password;
        join.expectedServer = place->expected;
        socket.emplace(net::Address{server.ip >> 24 == 127 ? net::kLocalIp : net::kAnyIp, 0});
        io = &*socket;
    } else {
        HostConfig config = options.host;
        config.online = match.kind == Match::Kind::Host;
        config.password = match.password;
        config.scene = match.scene;
        if (config.online) join.password = match.password;
        host.emplace(game, config);
        io = &host->connectLocal();
        const uint32_t ip = config.address.ip == net::kLocalIp ? net::kLocalIp : net::localIp();
        if (config.online && ip) status.set("address", brief({ip, host->port()}));
    }

    const cli::Args args = options.args;
    SceneRenderer renderer(screen.device, executableDir() / "shaders", game.root / "assets", graphicsOptions(screen.preferences, suggestedQuality(screen.device)),
                           terrainsOf(game), tilesOf(game));
    PlayView view(game, *io, server, secondsNow(), screen.device, options.sound, join, screen.preferences);
    if (const auto from = cli::text(args, "--camera")) view.fly(parseCamera(std::string(*from)));
    else if (cli::hasFlag(args, "--fly"))
        view.fly({.position = {22, 14, 34}, .yaw = radians(32), .pitch = radians(-14)});
    ClientSession& session = view.session();
    session.setLocalValue("@match", std::move(status));
    addBlocks(session.world(), std::min<uint64_t>(cli::number(args, "--blocks").value_or(0), 1'000'000));
    addLamps(session.world(), std::min<uint64_t>(cli::number(args, "--lamps").value_or(0), 100'000));
    addParticles(session.world(), std::min<uint64_t>(cli::number(args, "--particles").value_or(0), 10'000));
    addCharacters(session.world(), std::min<uint64_t>(cli::number(args, "--characters").value_or(0), 50'000));

    RenderStats stats;
    uint64_t frames = 0;
    const net::Seconds start = secondsNow();
    net::Seconds titleTime = start;
    net::Seconds animated = start;
    uint64_t titleFrames = 0;
    net::Seconds previous = start;
    net::Seconds slowest = 0; // depois do começo, que é sempre lento
    MatchList matches(game, {options.host.address.ip == net::kLocalIp ? net::kLocalIp : net::kBroadcastIp, kDiscoveryPort});
    Ending ending;
    bool entered = false;
    while (!screen.window.shouldClose() && !view.quitRequested() && !session.closed() && !ending.next && !ending.gaveUp &&
           (options.maxFrames == 0 || frames < options.maxFrames)) {
        screen.window.pollEvents();
        const net::Seconds now = secondsNow();
        if (now - start > 2) slowest = std::max(slowest, now - previous);
        previous = now;
        if (host) host->update(now);
        view.update(screen.window, &screen.window.input(), now);
        if (place && session.joined()) {
            known.remember(*place, session.serverFingerprint());
            place.reset();
        }
        if (view.actions().has("testPad") && view.actions().pressed("testPad")) testGamepads(screen.window);
        entered |= session.joined();
        std::string notice; // demora: a pessoa precisa saber o que se espera, e como desistir
        constexpr net::Seconds kQuick = 1;
        if (match.kind == Match::Kind::Join && !entered && now - start > kQuick) notice = std::format("Conectando a {}...   Esc desiste", brief(server));
        screen.ui.begin();
        drawScreens(view, renderer.animation(), notice);
        screen.ui.end();
        ending.next = view.takeMatch();
        ending.gaveUp = match.kind == Match::Kind::Join && !entered && screen.window.input().down(Key::Escape);
        if (const auto list = matches.update(view.searching(), now)) session.setLocalValue("@matches", *list);
        if (screen.switched()) view.nextPreference("fullscreen");
        if (view.preferences() != screen.preferences) screen.apply(view.preferences(), &renderer);
        screen.save();
        if (!screen.ready()) continue; // a partida continua
        if (rhi::CommandList* commands = screen.device.beginFrame()) {
            renderer.animate(session.world(), static_cast<float>(std::min(now - std::exchange(animated, now), 0.25)), &session.physics(),
                             session.sceneNumber());
            view.showVideos(*commands, renderer);
            stats = renderer.render(*commands, view.camera(), session.settings(), session.world(), {}, view.hidden(), ropes(session.world()));
            screen.ui.drawOver(*commands);
            screen.device.endFrame();
            ++frames;
        }

        if (options.numbers && now - titleTime >= 0.5) {
            screen.window.setTitle(std::format("{} | {:.0f} FPS | {} de {} objetos | {}", game.name,
                                               static_cast<double>(frames - titleFrames) / (now - titleTime), stats.visible,
                                               stats.instances,
                                               session.joined() ? std::format("rede {:.0f} ms", session.roundTrip() * 1000)
                                                                : std::string("conectando...")));
            titleTime = now;
            titleFrames = frames;
        }
    }
    screen.device.waitIdle();
    screen.window.captureMouse(false);
    screen.save(true);

    const double elapsed = secondsNow() - start;
    log::info("{} quadros em {:.2f} s ({:.0f} FPS; o pior levou {:.1f} ms); {} objetos, {} visíveis, {} em sombras, {} lâmpadas, {} partículas", frames, elapsed,
              static_cast<double>(frames) / elapsed, slowest * 1000, stats.instances, stats.visible, stats.shadowDraws, stats.lamps,
              stats.particles);
    if (!session.closed()) return ending;
    log::error("Fora da partida: {}", session.closeReason());
    using Problem = net::Client::Problem;
    const bool insisted = session.problem() == Problem::WrongServer && place && place->pinned; // o código foi escrito à mão
    return {.next = {}, .gaveUp = false, .reason = session.closeReason(), .problem = insisted || session.problem() == Problem::None ? Problem::Other : session.problem()};
}

std::optional<Match> choose(Screen& screen, StartMenu& menu) {
    constexpr rhi::Color kBackground{0.05f, 0.06f, 0.08f, 1};
    ImGuiIO& io = ImGui::GetIO();
    constexpr ImGuiConfigFlags kNavigation = ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= kNavigation;
    std::optional<Match> choice;
    while (!choice && !menu.quit() && !screen.window.shouldClose()) {
        screen.window.pollEvents();
        screen.ui.begin();
        choice = menu.draw(screen.window.input(), secondsNow());
        screen.ui.end();
        if (screen.switched()) {
            Preferences wanted = screen.preferences;
            wanted.fullscreen = !wanted.fullscreen;
            screen.apply(wanted, nullptr);
        }
        screen.save();
        if (!screen.ready()) continue;
        if (rhi::CommandList* commands = screen.device.beginFrame()) {
            screen.ui.draw(*commands, kBackground);
            screen.device.endFrame();
        }
    }
    io.ConfigFlags &= ~kNavigation; // no jogo, quem cuida disso são as telas dele
    return choice;
}

Extent2D windowSize(cli::Args args) {
    const auto text = cli::text(args, "--size");
    if (!text) return {1280, 720};
    Extent2D size;
    const char *const end = text->data() + text->size(), *at = std::from_chars(text->data(), end, size.width).ptr;
    if (at == end || *at != 'x' || std::from_chars(at + 1, end, size.height).ptr != end || size.empty() || size.width > 7680 || size.height > 4320)
        throw std::invalid_argument("--size é como 1920x1080");
    return size;
}

int run(cli::Args args) {
    if (cli::hasFlag(args, "--help")) {
        std::puts(kHelp);
        return 0;
    }
    const auto gameDir = cli::text(args, "--game");
    const bool distributed = !gameDir && exported();
    const Game game = loadGame(gameDir ? fromUtf8(*gameDir)
                                       : distributed ? exportedGame() : executableDir() / "games" / "demo");

    Options options{.args = args};
    options.maxFrames = cli::number(args, "--frames").value_or(0);
    options.sound = !cli::hasFlag(args, "--mute");
    options.numbers = !distributed;
    if (!cli::hasFlag(args, "--no-save")) {
        const auto chosen = cli::text(args, "--saves");
        const std::filesystem::path folder = chosen ? std::filesystem::absolute(fromUtf8(*chosen)) : userDataDir(game.id);
        options.identity = loadKey(folder / "player.key");
        options.knownServers = folder / "known_servers.json";
        options.preferences = folder / "preferences.json";
        options.host.saves = folder / "save";
        if (distributed) logToFile(folder / "log.txt");
    }
    const uint64_t port = cli::number(args, "--port").value_or(kGamePort);
    if (port > UINT16_MAX) throw std::invalid_argument("--port deve ir até 65535");
    options.host.address = {cli::hasFlag(args, "--this-computer") ? net::kLocalIp : net::kAnyIp, static_cast<uint16_t>(port)};
    options.host.maxPlayers = game.maxPlayers;

    std::optional<Match> direct = Match{};
    if (const auto address = cli::text(args, "--join")) direct = Match{.kind = Match::Kind::Join, .address = std::string(*address)};
    else if (cli::hasFlag(args, "--lan")) direct->kind = Match::Kind::Join;
    else if (cli::hasFlag(args, "--host")) direct->kind = Match::Kind::Host;
    else if (cli::hasFlag(args, "--menu") || (distributed && game.multiplayer)) direct.reset();

    if (direct) {
        direct->password = cli::text(args, "--password").value_or("");
        direct->trustNew = cli::hasFlag(args, "--trust-new-server");
        direct->scene = cli::text(args, "--scene").value_or("");
    }

    const Preferences preferences = startingPreferences(args, options.preferences);
    Window window({.title = game.name, .size = windowSize(args), .background = cli::hasFlag(args, "--background")});
    window.resize(preferences.window);
    window.setFullscreen(preferences.fullscreen);
    if (const std::filesystem::path icon = game.root / "icon.png"; std::filesystem::exists(icon))
        window.setIcon(decodePng(readFile(icon)));
    const auto device = rhi::createVulkanDevice({
        .window = window.native(),
        .size = window.size(),
        .vsync = preferences.vsync,
        .validation = kDebugBuild || cli::hasFlag(args, "--validation"),
    });
    Ui ui(window, *device, executableDir(), {});
    Screen screen{window, *device, ui, window.size(), preferences, options.preferences, {}, false};

    // Uma partida depois da outra: a da linha de comando ou da tela inicial e as que a pessoa pede nas telas do jogo.
    std::optional<StartMenu> menu;
    if (!direct) menu.emplace(game);
    std::optional<Match> match = direct ? direct : choose(screen, *menu);
    bool asked = false; // foi pedida em uma tela do jogo: se não der certo, ele recomeça e a tela diz por quê
    Ending before;
    std::string tried; // o último endereço
    while (match) {
        if (match->kind == Match::Kind::Join) tried = match->address;
        Ending ending;
        try {
            blackOut(screen);
            ending = play(screen, game, *match, options, describe(*match, before, tried));
        } catch (const std::runtime_error& error) { // porta ocupada, endereço inválido...
            if (!asked && !menu) throw;
            log::error("{}", error.what());
            device->waitIdle();
            ending = {.next = {}, .gaveUp = false, .reason = error.what(), .problem = net::Client::Problem::Other};
        }
        window.setTitle(game.name);
        if (window.shouldClose()) break;
        if (ending.next) {
            asked = true;
            before = {};
            match = ending.next;
        } else if (ending.gaveUp && menu && !asked) {
            menu->explain("", match);
            match = choose(screen, *menu);
        } else if (ending.gaveUp) {
            before = {};
            match = Match{};
        } else if (ending.reason.empty()) {
            break;
        } else if (asked) {
            asked = false;
            before = ending;
            match = Match{};
        } else if (menu) {
            menu->explain(ending.reason, match->kind == Match::Kind::Join ? match : std::nullopt, ending.problem);
            match = choose(screen, *menu);
        } else if (distributed) {
            throw std::runtime_error("Fora da partida: " + ending.reason);
        } else {
            return 3;
        }
    }
    device->waitIdle();
    if (const uint32_t errors = device->validationErrors()) {
        log::error("{} erro(s) de validação do Vulkan", errors);
        return 2;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run({argv, static_cast<size_t>(argc)});
    } catch (const std::exception& error) {
        log::error("{}", error.what());
        if (argc == 1 && exported()) showErrorBox("Não foi possível abrir o jogo", error.what()); // não há console
        return 1;
    }
}
