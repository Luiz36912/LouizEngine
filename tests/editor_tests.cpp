#include "check.h"

#include <actions.h>
#include <editor.h>
#include <engine/core/file.h>
#include <engine/physics/vehicle.h>
#include <engine/platform/filesystem.h>
#include <engine/rhi/vulkan/vulkan_device.h>
#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>
#include <engine/streaming/parts.h>
#include <engine/terrain/library.h>
#include <engine/ui/ui.h>

#include <imgui_internal.h> // posição dos painéis

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace eng;

// Usa o editor de verdade, com mouse e teclado simulados, em uma cópia da demonstração.
namespace {

constexpr float kStep = 1.0f / 60;

// Mouse, teclado e foco reais atrapalhariam: usar o computador ou abrir outra janela durante o
// teste cortaria um arrasto no meio. Só passam os eventos enviados por send().
bool sending = false;

bool SDLCALL onlySimulated(void*, SDL_Event* event) {
    const bool input = (event->type >= SDL_EVENT_KEY_DOWN && event->type < SDL_EVENT_CLIPBOARD_UPDATE) ||
                       event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_FOCUS_LOST ||
                       event->type == SDL_EVENT_WINDOW_MOUSE_ENTER || event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE;
    return sending || !input;
}

// Fixo: o mapa do sistema muda com o idioma do teclado e pode vir inválido logo que a janela abre.
SDL_Keycode keycode(SDL_Scancode code) {
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return SDLK_A + static_cast<SDL_Keycode>(code - SDL_SCANCODE_A);
    switch (code) {
    case SDL_SCANCODE_RETURN: return SDLK_RETURN;
    case SDL_SCANCODE_ESCAPE: return SDLK_ESCAPE;
    case SDL_SCANCODE_DELETE: return SDLK_DELETE;
    case SDL_SCANCODE_F5: return SDLK_F5;
    case SDL_SCANCODE_LCTRL: return SDLK_LCTRL;
    case SDL_SCANCODE_RIGHT: return SDLK_RIGHT;
    case SDL_SCANCODE_LEFT: return SDLK_LEFT;
    case SDL_SCANCODE_DOWN: return SDLK_DOWN;
    default: throw std::invalid_argument("tecla sem código no teste");
    }
}

void send(SDL_Event& event) {
    sending = true;
    SDL_PushEvent(&event);
    sending = false;
}

struct Session {
    explicit Session(const std::filesystem::path& game)
        : window({.title = "Teste do editor", .size = {1280, 720}}),
          device(rhi::createVulkanDevice(
              {.window = window.native(), .size = window.size(), .vsync = false, .validation = true})),
          ui(window, *device, executableDir(), {}), editor(window, *device, game, false) {
        SDL_SetEventFilter(onlySimulated, nullptr);
        // Com foco, que o sistema passa adiante quando outra janela fecha, o ImGui usaria a posição real do mouse.
        SDL_SetWindowFocusable(static_cast<SDL_Window*>(window.native().handle), false);
    }
    ~Session() { device->waitIdle(); }

    void frame() {
        window.pollEvents();
        ui.begin();
        editor.update(kStep);
        ui.end();
        if (rhi::CommandList* commands = device->beginFrame()) {
            editor.render(*commands);
            ui.draw(*commands, {});
            device->endFrame();
        }
    }
    void frames(int count) {
        for (int i = 0; i < count; ++i) frame();
    }
    // Com o argumento --show, deixa cada etapa um tempo na tela.
    void show(const char* what) {
        frames(3);
        if (!showing) return;
        std::printf("%s\n", what);
        std::fflush(stdout);
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
             std::chrono::steady_clock::now() < end;)
            frame();
    }

    SDL_WindowID id() { return SDL_GetWindowID(static_cast<SDL_Window*>(window.native().handle)); }
    void mouse(ImVec2 at) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = id();
        event.motion.x = at.x;
        event.motion.y = at.y;
        send(event);
    }
    void button(ImVec2 at, bool down) {
        mouse(at);
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = id();
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = at.x;
        event.button.y = at.y;
        send(event);
        frames(2);
    }
    void click(ImVec2 at) {
        button(at, true);
        button(at, false);
        frames(2);
    }
    void drag(ImVec2 from, ImVec2 to) {
        button(from, true);
        for (int i = 1; i <= 10; ++i) {
            const float t = static_cast<float>(i) / 10;
            mouse({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t});
            frame();
        }
        button(to, false);
        frames(2);
    }
    void key(SDL_Scancode code, bool control = false) {
        const auto stroke = [&](SDL_Scancode scancode, bool down, bool held) { // held = Ctrl depois do evento
            SDL_Event event{};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.windowID = id();
            event.key.scancode = scancode;
            event.key.key = keycode(scancode);
            event.key.mod = held ? SDL_KMOD_LCTRL : SDL_KMOD_NONE;
            event.key.down = down;
            send(event);
        };
        if (control) stroke(SDL_SCANCODE_LCTRL, true, true);
        stroke(code, true, control);
        frames(2);
        stroke(code, false, control);
        if (control) stroke(SDL_SCANCODE_LCTRL, false, false);
        frames(3);
    }
    void type(const char* text) {
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.windowID = id();
        event.text.text = text;
        send(event);
        frames(2);
    }

    Window window;
    std::unique_ptr<rhi::Device> device;
    Ui ui;
    Editor editor;
    bool showing = false;
};

ImRect panel(const char* name) {
    const ImGuiWindow* window = ImGui::FindWindowByName(name);
    return window ? window->InnerRect : ImRect();
}

// Primeira linha da lista dentro de um painel.
ImVec2 firstRow(const char* parent) {
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
        if (window->ParentWindow && std::strcmp(window->ParentWindow->Name, parent) == 0 &&
            std::strstr(window->Name, "lista"))
            return {window->InnerRect.GetCenter().x, window->InnerRect.Min.y + ImGui::GetTextLineHeightWithSpacing() / 2};
    return {};
}

ObjectId named(const SceneDocument& scene, const std::string& name, ObjectId parent = kSceneRoot) {
    for (const ObjectId object : scene.children(parent))
        if (scene.name(object) == name) return object;
    return 0;
}

void use(Session& session, const std::filesystem::path& sceneFile) {
    Workspace& workspace = session.editor.workspace();
    SceneDocument& scene = workspace.document;
    const std::string original = scene.save();
    session.frames(5);
    session.show("aberto");

    // Aproxima de um objeto e o escolhe clicando no meio da cena.
    const ObjectId elevator = named(scene, "Elevador");
    CHECK(elevator != 0);
    const auto position = [&] { return scene.world().get<Transform>(scene.entity(elevator)).position; };
    workspace.select({elevator});
    session.frames(2);
    session.key(SDL_SCANCODE_F);
    workspace.select({});
    session.frames(2);
    const ImVec2 center = panel("Cena").GetCenter();
    session.click(center);
    CHECK(workspace.primary() == elevator);
    session.show("selecionado");

    // Arrasta pela alça do centro: um passo só no histórico, que volta ao exato original.
    const Vec3 before = position();
    session.drag(center, {center.x + 90, center.y - 40});
    CHECK(length(position() - before) > 0.1f);
    CHECK(scene.undoLabel() && *scene.undoLabel() == "Mover objeto");
    session.show("arrastado");
    session.key(SDL_SCANCODE_Z, true);
    CHECK(position() == before && !scene.undoLabel() && scene.save() == original);

    // Nome digitado no painel de propriedades.
    const ImRect properties = panel("Propriedades");
    session.click({properties.Max.x - 60, properties.Min.y + ImGui::GetFrameHeight()});
    session.key(SDL_SCANCODE_A, true);
    session.type("Plataforma ção");
    session.key(SDL_SCANCODE_RETURN);
    CHECK(scene.name(elevator) == "Plataforma ção");
    session.show("renomeado");

    // Duplicar, apagar e desfazer tudo.
    const size_t count = scene.objectCount();
    session.key(SDL_SCANCODE_D, true);
    CHECK(scene.objectCount() == count + 1 && workspace.primary() != elevator);
    session.key(SDL_SCANCODE_DELETE);
    CHECK(scene.objectCount() == count && workspace.selection().empty());
    while (scene.undoLabel()) session.key(SDL_SCANCODE_Z, true);
    CHECK(scene.save() == original && !scene.modified());

    // Lista: escolher, pôr em um grupo e trocar a ordem.
    const std::vector<ObjectId> roots = scene.children(kSceneRoot);
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 row = firstRow("Objetos");
    session.click(row);
    CHECK(workspace.primary() == roots[0]);
    CHECK(scene.name(roots[2]) == "Torre");
    session.drag({row.x, row.y + line}, {row.x, row.y + line * 2});
    CHECK(scene.parent(roots[1]) == roots[2]);
    session.key(SDL_SCANCODE_Z, true);
    session.drag({row.x, row.y + line}, {row.x, row.y - line * 0.4f});
    CHECK(scene.children(kSceneRoot)[0] == roots[1] && scene.children(kSceneRoot)[1] == roots[0]);
    session.key(SDL_SCANCODE_Z, true);
    CHECK(scene.children(kSceneRoot) == roots && scene.save() == original);

    // Um modelo arrastado do painel de arquivos para a cena.
    const ImVec2 file = firstRow("Arquivos");
    session.drag({file.x, file.y + ImGui::GetFrameHeightWithSpacing()}, center);
    const Model* model = scene.world().find<Model>(scene.entity(workspace.primary()));
    CHECK(scene.objectCount() == count + 1 && model && model->asset.text() == "models/ball.glb");
    session.show("modelo solto na cena");
    session.key(SDL_SCANCODE_Z, true);
    CHECK(scene.save() == original);

    // Alças de girar e de escala, só para passar pelo desenho delas.
    workspace.select({elevator});
    session.key(SDL_SCANCODE_E);
    session.show("girar");
    session.key(SDL_SCANCODE_R);
    session.show("escala");
    session.key(SDL_SCANCODE_W);

    // Trocar a qualidade com a GPU em uso.
    for (const Quality quality : {Quality::Low, Quality::Medium, Quality::High}) {
        session.editor.setQuality(quality);
        session.show("qualidade");
    }

    // Por onde dá para andar: aparece aos poucos e acompanha as mudanças.
    session.editor.showWalkable(true);
    session.frames(30);
    session.show("onde dá para andar");
    session.key(SDL_SCANCODE_D, true);
    session.frames(3);
    while (scene.undoLabel()) session.key(SDL_SCANCODE_Z, true);
    session.editor.showWalkable(false);
    workspace.select({elevator});
    session.frames(1);
    CHECK(scene.save() == original);

    // Jogar não muda a cena, e alterações não salvas valem no teste.
    session.key(SDL_SCANCODE_F5);
    CHECK(session.editor.playing());
    session.frames(120);
    session.show("jogando");
    CHECK(session.editor.playing() && scene.save() == original);
    session.key(SDL_SCANCODE_F5);
    CHECK(!session.editor.playing());

    // Salvar; depois, um arquivo alterado por fora não é apagado sem perguntar.
    session.key(SDL_SCANCODE_D, true);
    CHECK(scene.modified());
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified() && readTextFile(sceneFile) == scene.save());
    session.key(SDL_SCANCODE_DELETE);
    CHECK(scene.modified());
    writeTextFile(sceneFile, "de outro programa");
    session.key(SDL_SCANCODE_S, true);
    session.show("arquivo mudou");
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && readTextFile(sceneFile) == "de outro programa");
    session.key(SDL_SCANCODE_ESCAPE);
    CHECK(scene.modified() && readTextFile(sceneFile) == "de outro programa");
    CHECK(session.device->validationErrors() == 0);
}

// O menu da demonstração, com mouse e teclado: campo de texto, câmeras, configurações, vídeo e o botão de sair.
void playDemoMenu(Session& session) {
    session.key(SDL_SCANCODE_F5);
    session.frames(60);
    PlayView& view = *session.editor.playView();
    ClientSession& game = view.session();
    const auto shows = [&](const char* screen) {
        const auto found = game.gui().screens.find(screen);
        return found != game.gui().screens.end() && found->second;
    };
    const auto open = [&] { return shows("menu"); };
    const auto rig = [&] { return game.world().get<CameraRig>(game.player()); };
    // A partir do centro do menu, em pontos.
    const auto at = [&](float x, float y) {
        const ImRect image = ImGui::FindWindowByName("Cena")->InnerRect;
        const float scale = std::min(image.GetHeight() / 720, image.GetWidth() / 960);
        return ImVec2(image.GetCenter().x + x * scale, image.GetCenter().y + y * scale);
    };
    const auto openMenu = [&] {
        session.click(at(-300, 200)); // o teclado vai para o jogo
        CHECK(!open());
        session.key(SDL_SCANCODE_ESCAPE);
        session.frames(10);
        CHECK(open());
    };
    session.show("painel do jogo");
    CHECK(game.joined() && view.hidden() == Entity{});

    openMenu();
    session.show("menu do jogo");
    session.click(at(0, -101));
    session.type("Zé");
    session.key(SDL_SCANCODE_RETURN);
    session.frames(10);
    session.show("nome no menu");
    CHECK(open() && game.gui().values.at("name") == Json("Zé"));
    session.click(at(-42, -25));
    session.frames(10);
    session.show("primeira pessoa");
    CHECK(!open() && rig().mode == StringId("first") && view.hidden() == game.player());

    openMenu(); // setas a partir do primeiro botão
    session.key(SDL_SCANCODE_RIGHT);
    session.key(SDL_SCANCODE_RIGHT);
    session.show("menu com setas");
    session.key(SDL_SCANCODE_RETURN);
    session.frames(10);
    session.show("de cima");
    CHECK(!open() && !rig().turn && std::abs(view.camera().pitch - radians(-70)) < 0.001f);

    openMenu();
    session.click(at(124, -25));
    session.frames(10);
    session.show("mirante");
    CHECK(rig().mode == StringId("fixed") && length(view.camera().position - Vec3{26, 16, 30}) < 0.001f);

    openMenu();
    session.click(at(0, 73));
    session.frames(10);
    session.mouse(at(-440, -300)); // longe: só o teclado escolhe
    session.frames(2);
    CHECK(!open() && shows("settings"));
    const Preferences& chosen = view.preferences();
    session.key(SDL_SCANCODE_RIGHT); // a qualidade já vem escolhida; as setas para os lados a mudam, e não passam a outro botão
    CHECK(chosen.quality == "low");
    session.key(SDL_SCANCODE_LEFT);
    session.key(SDL_SCANCODE_LEFT);
    CHECK(chosen.quality == "high");
    session.key(SDL_SCANCODE_DOWN);
    session.key(SDL_SCANCODE_DOWN);
    session.key(SDL_SCANCODE_RETURN); // sem "click", vale "right"
    CHECK(!chosen.subtitles && !chosen.fullscreen && chosen.quality == "high");
    session.key(SDL_SCANCODE_LEFT);
    CHECK(chosen.subtitles);
    session.key(SDL_SCANCODE_DOWN);
    session.key(SDL_SCANCODE_LEFT);
    session.key(SDL_SCANCODE_LEFT);
    CHECK(chosen.volume == 90 && shows("settings"));
    session.show("configurações");
    session.click(at(80, 57)); // o meio do controle do volume
    session.frames(2);
    CHECK(chosen.volume >= 40 && chosen.volume <= 60 && chosen.volume % 5 == 0);
    session.key(SDL_SCANCODE_ESCAPE);
    session.frames(10);
    CHECK(open() && !shows("settings"));
    session.click(at(0, 22));
    session.frames(60);
    const auto film = [&] {
        const auto found = game.gui().screens.find("video");
        return found != game.gui().screens.end() && found->second;
    };
    CHECK(!open() && film());
    session.show("vídeo na tela");
    session.key(SDL_SCANCODE_ESCAPE); // pula
    session.frames(10);
    CHECK(!open() && !film());

    openMenu();
    session.key(SDL_SCANCODE_ESCAPE); // GuiScreen::back
    session.frames(10);
    CHECK(!open());
    openMenu();
    session.click(at(0, 173));
    CHECK(!session.editor.playing());
    session.frames(2);
}

// Contorno da fonte e lista de campos, com o fogo já queimando.
void selectParticles(Session& session) {
    Workspace& workspace = session.editor.workspace();
    const ObjectId fire = named(workspace.document, "Fogo", named(workspace.document, "Fogueira"));
    CHECK(fire != 0);
    workspace.select({fire});
    session.frames(2);
    session.key(SDL_SCANCODE_F);
    session.frames(30);
    session.show("partículas");
    workspace.select({});
    session.frames(2);
}

// Personagem: troca a animação pela lista de nomes que vem do modelo.
void chooseAnimation(Session& session) {
    Workspace& workspace = session.editor.workspace();
    SceneDocument& scene = workspace.document;
    const std::string original = scene.save();
    const ObjectId person = named(scene, "Beto");
    CHECK(person != 0);
    workspace.select({person});
    session.frames(2);
    session.key(SDL_SCANCODE_F);

    // Desce o mouse pela janela até o item com este identificador e clica.
    const auto clickItem = [&](const ImGuiWindow& window, ImGuiID item) {
        const ImRect area = window.InnerRect;
        for (float y = area.Min.y + 4; y < area.Max.y; y += 6) {
            const ImVec2 at(area.Min.x + area.GetWidth() * 0.7f, y);
            session.mouse(at);
            session.frames(2);
            if (ImGui::GetCurrentContext()->HoveredIdPreviousFrame != item) continue;
            session.click(at);
            return true;
        }
        return false;
    };
    const ImGuiWindow& panel = *ImGui::FindWindowByName("Propriedades");
    const auto number = static_cast<int>(person);
    ImGuiID combo = ImHashData(&number, sizeof(number), panel.ID);
    for (const char* part : {"Animation", "Animation", "Animation.clip", "##valor"}) combo = ImHashStr(part, 0, combo);
    CHECK(clickItem(panel, combo));
    session.show("lista de animações");
    const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
    CHECK(popups.Size == 1);
    if (popups.Size == 1) CHECK(clickItem(*popups[0].Window, ImHashStr("Wave", 0, popups[0].Window->ID)));
    CHECK(scene.world().get<Animation>(scene.entity(person)).clip == StringId("Wave"));
    session.frames(20);
    session.show("outra animação");
    session.key(SDL_SCANCODE_Z, true);
    CHECK(scene.save() == original);
    workspace.select({});
}

// Exporta pelo menu, para uma pasta do teste.
void exportFromMenu(Session& session, const std::filesystem::path& output) {
    const auto popup = [] {
        const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        return popups.Size ? popups.back().Window : nullptr;
    };
    session.editor.askExport(output);
    session.frames(3);
    session.show("exportar");
    CHECK(popup() && std::strstr(popup()->Name, "Exportar jogo"));
    if (!popup()) return;
    const ImGuiID button = ImHashStr("Exportar", 0, popup()->ID);
    const ImRect area = popup()->InnerRect;
    for (float y = area.Max.y - 4; y > area.Min.y; y -= 6) {
        const ImVec2 at(area.Min.x + 40, y);
        session.mouse(at);
        session.frames(2);
        if (ImGui::GetCurrentContext()->HoveredIdPreviousFrame != button) continue;
        session.click(at);
        break;
    }
    session.frames(3);
    session.show("exportado");
    CHECK(std::filesystem::exists(output / fromUtf8("Demonstração") / "game" / "game.json"));
    session.key(SDL_SCANCODE_ESCAPE);
    session.frames(3);
    CHECK(!popup());
}

// Torna um objeto reutilizável, muda o original e vê a cópia mudar; abre e cria outras cenas.
void reuseObjects(Session& session, const std::filesystem::path& game) {
    Workspace& workspace = session.editor.workspace();
    SceneDocument& scene = workspace.document;
    const auto popup = [] {
        const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        return popups.Size > 0 ? popups.back().Window : nullptr;
    };
    const auto open = [&](const char* file) {
        workspace.openRequest = file;
        session.frames(5);
        CHECK(!popup() && workspace.file == file);
    };
    const auto count = [](World& world, const char* text) {
        int found = 0;
        world.each<const Name>([&](Entity, const Name& name) { found += name.value == StringId(text); });
        return found;
    };

    const ObjectId fire = named(scene, "Fogueira");
    const size_t objects = scene.objectCount();
    workspace.select({fire});
    session.frames(2);
    session.key(SDL_SCANCODE_F);
    workspace.reuseRequest = fire;
    session.frames(5);
    session.show("nome do objeto reutilizável");
    CHECK(popup() && std::strstr(popup()->Name, "Nome do arquivo"));
    session.key(SDL_SCANCODE_RETURN); // o nome sugerido
    CHECK(!popup() && scene.original(fire) == "fogueira.json" && workspace.primary() == fire);
    CHECK(scene.children(fire).empty() && scene.objectCount() < objects && count(scene.world(), "Fumaça") == 1);
    CHECK(std::filesystem::exists(game / "objects" / "fogueira.json"));
    session.show("cópia selecionada");

    // Com mudanças a salvar, pergunta antes de abrir outro arquivo.
    workspace.openRequest = "objects/fogueira.json";
    session.frames(5);
    CHECK(popup() && std::strstr(popup()->Name, "Salvar") && workspace.file == "scenes/main.json");
    session.key(SDL_SCANCODE_ESCAPE);
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified());

    open("objects/fogueira.json");
    CHECK(scene.children(kSceneRoot).size() == 1 && workspace.primary() == scene.children(kSceneRoot).front());
    session.show("original aberto");
    const ObjectId smoke = named(scene, "Fumaça", workspace.primary());
    scene.setField(std::array{smoke}, *scene.registry().find("Name"), "value", "Vapor");
    scene.setField(std::array{workspace.primary()}, *scene.registry().find("Transform"), "scale", fields::toJson(Vec3{2, 2, 2}));
    session.key(SDL_SCANCODE_F5); // joga a cena que estava aberta, com o original ainda não salvo
    session.frames(60);
    CHECK(session.editor.playing() && count(session.editor.playView()->session().world(), "Vapor") == 1);
    session.key(SDL_SCANCODE_F5);
    scene.duplicate(std::array{workspace.primary()});
    session.key(SDL_SCANCODE_S, true);
    CHECK(scene.modified()); // recusado: duas raízes
    session.key(SDL_SCANCODE_Z, true);
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified());

    open("scenes/main.json");
    const ObjectId copy = named(scene, "Fogueira");
    CHECK(count(scene.world(), "Vapor") == 1 && scene.world().get<Transform>(scene.entity(copy)).scale.x == 2);
    CHECK(scene.world().get<Transform>(scene.entity(copy)).position == Vec3(17, 0, 21));

    // Joga a cena aberta, e não a primeira do jogo.
    open("scenes/cave.json");
    session.show("segunda cena");
    session.key(SDL_SCANCODE_F5);
    session.frames(90);
    session.show("jogando a segunda cena");
    CHECK(session.editor.playing() && count(session.editor.playView()->session().world(), "Tocha") == 6);
    session.key(SDL_SCANCODE_F5);

    createScene(game, "nova.json");
    CHECK(throws<std::runtime_error>([&] { createScene(game, "nova.json"); }));
    CHECK(throws<std::runtime_error>([&] { createScene(game, "../fora.json"); }));
    open("scenes/nova.json");
    CHECK(scene.objectCount() == 2);
    session.show("cena nova");
    CHECK(suggestedFileName("Lâmpada de RUA!") == "lampada-de-rua" && suggestedFileName("--") == "objeto");
    open("scenes/main.json");
    CHECK(session.device->validationErrors() == 0);
}

// "Criar", "Carro": corpo, rodas e bancos de uma vez, e um só passo no histórico.
void createCar(Session& session) {
    Workspace& workspace = session.editor.workspace();
    SceneDocument& scene = workspace.document;
    const std::string original = scene.save();
    const ImRect list = panel("Objetos");
    session.click({list.Min.x + 25, list.Min.y + ImGui::GetFrameHeight() * 0.8f});
    const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
    CHECK(popups.Size == 1 && popups[0].Window);
    if (popups.Size != 1 || !popups[0].Window) return;
    session.show("menu criar");
    ImGuiWindow& menu = *popups[0].Window;
    const ImGuiID item = menu.GetID("Carro");
    for (float y = menu.InnerRect.Min.y + 4; y < menu.InnerRect.Max.y && popups.Size > 0; y += 6) {
        const ImVec2 at(menu.InnerRect.Min.x + 40, y);
        session.mouse(at);
        session.frames(2);
        if (ImGui::GetCurrentContext()->HoveredIdPreviousFrame == item) session.click(at);
    }
    const ObjectId car = workspace.primary();
    CHECK(car && scene.name(car) == "Carro" && scene.children(car).size() == 7);
    CHECK(scene.world().has<Vehicle>(scene.entity(car)) && scene.undoLabel() && *scene.undoLabel() == "Criar Carro");
    session.key(SDL_SCANCODE_F);
    std::vector<ObjectId> parts(scene.children(car).begin(), scene.children(car).end());
    workspace.select(parts); // rodas e saídas aparecem por cima da cena
    session.show("carro");
    session.key(SDL_SCANCODE_Z, true);
    CHECK(scene.save() == original);
}

// Passa o mouse pelo painel até achar o item.
void clickItem(Session& session, const char* name, ImGuiID item) {
    const ImRect area = panel(name);
    for (float y = area.Min.y + 4; y < area.Max.y; y += 6)
        for (const float x : {30.0f, 110.0f, area.GetWidth() * 0.65f}) {
            const ImVec2 at(area.Min.x + x, y);
            session.mouse(at);
            session.frames(2);
            if (ImGui::GetCurrentContext()->HoveredIdPreviousFrame == item) return session.click(at);
        }
    CHECK(!"item não encontrado");
}

// Esculpe com o mouse, desfaz, salva e joga; depois cria um terreno do zero.
void sculpt(Session& session, const std::filesystem::path& game) {
    Workspace& workspace = session.editor.workspace();
    workspace.openRequest = "scenes/valley.json";
    session.frames(6);
    const SceneDocument& scene = workspace.document;
    CHECK(workspace.file == "scenes/valley.json" && !scene.modified());
    ImGui::SetWindowFocus("Terreno");
    session.frames(3);
    const StringId asset("terrains/valley.terrain");
    const TerrainPtr original = workspace.game.terrains.find(asset);
    CHECK(original);
    if (!original) return;
    const auto tool = [&](const char* label) {
        ImGuiWindow* window = ImGui::FindWindowByName("Terreno");
        clickItem(session, "Terreno", ImHashStr(label, 0, window->GetID("pincéis")));
    };
    const auto heights = [&] {
        const auto all = workspace.game.terrains.find(asset)->heights();
        return std::vector<float>(all.begin(), all.end());
    };
    const std::vector<float> before = heights();
    const ImVec2 center = panel("Cena").GetCenter();
    const ImVec2 aside(center.x + 120, center.y + 40);
    tool("Erguer");
    session.drag(center, aside);
    session.frames(3);
    session.show("terreno erguido");
    const std::vector<float> raised = heights();
    CHECK(raised != before && scene.modified() && scene.undoLabel() && *scene.undoLabel() == "Erguer terreno");
    CHECK(std::ranges::equal(original->heights(), before)); // o que estava aberto antes não muda
    session.key(SDL_SCANCODE_Z, true);
    CHECK(heights() == before && !scene.modified());
    session.key(SDL_SCANCODE_Y, true);
    CHECK(heights() == raised && scene.modified());

    const auto plants = [&] {
        size_t total = 0;
        for (const auto& point : workspace.game.terrains.find(asset)->plants()) total += point[0];
        return total;
    };
    tool("Plantar");
    const size_t grass = plants();
    session.show("escolha da planta");
    session.drag(aside, center);
    CHECK(plants() > grass);
    tool("Pintar chão");
    session.show("escolha do chão");

    // Joga com o relevo ainda não salvo.
    session.key(SDL_SCANCODE_F5);
    session.frames(30);
    CHECK(session.editor.playing());
    session.show("jogando no terreno");
    session.key(SDL_SCANCODE_F5);
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified());
    CHECK(std::ranges::equal(TerrainLibrary(game / "assets").find(asset)->heights(), raised));

    session.key(SDL_SCANCODE_W); // volta a escolher objetos
    session.click(center);
    CHECK(heights() == raised && workspace.primary() && scene.world().has<Terrain>(scene.entity(workspace.primary())));
    session.show("terreno selecionado");

    workspace.openRequest = "scenes/nova.json";
    session.frames(6);
    session.show("cena sem terreno");
    workspace.terrainRequest = true;
    session.frames(3);
    session.show("criar terreno");
    session.key(SDL_SCANCODE_ESCAPE);
    workspace.createTerrain({.name = "ilha", .side = 128});
    CHECK(throws<std::runtime_error>([&] { workspace.createTerrain({.name = "ilha"}); }));
    CHECK(throws<std::runtime_error>([&] { workspace.createTerrain({.name = "../ilha"}); }));
    CHECK(scene.objectCount() == 3 && std::filesystem::exists(game / "assets" / "terrains" / "ilha.terrain"));
    session.key(SDL_SCANCODE_F);
    session.show("terreno criado");
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified() && session.device->validationErrors() == 0);
    ImGui::SetWindowFocus("Propriedades");
    workspace.openRequest = "scenes/main.json";
    session.frames(6);
}

} // namespace

// Pinta um mapa de blocos na vista 2D, desfaz, muda um bloco, salva e joga; depois cria um mapa do zero.
void paintTiles(Session& session, const std::filesystem::path& game) {
    Workspace& workspace = session.editor.workspace();
    workspace.openRequest = "scenes/platformer.json";
    session.frames(6);
    const SceneDocument& scene = workspace.document;
    CHECK(workspace.file == "scenes/platformer.json" && !scene.modified() && session.editor.viewport().flat());
    const StringId asset("pixel/level.tiles");
    const auto cells = [&] {
        const auto all = workspace.game.tiles.find(asset)->cells();
        return std::vector<uint16_t>(all.begin(), all.end());
    };
    const std::vector<uint16_t> before = cells();
    workspace.later([&] { workspace.select({scene.object(chosenTiles(workspace))}); });
    ImGui::SetWindowFocus("Blocos");
    session.frames(3);
    session.show("mapa de blocos");
    const auto tool = [&](const char* label) { clickItem(session, "Blocos", ImHashStr(label, 0, ImGui::FindWindowByName("Blocos")->ID)); };
    // Onde uma casa aparece na tela.
    const auto cell = [&](float x, float y) {
        const Viewport& view = session.editor.viewport();
        return *Projection(view.camera(), view.corner(), view.size()).toScreen({x + 0.5f, y + 0.5f, 0});
    };
    const auto tile = [&](int x, int y) { return workspace.game.tiles.find(asset)->tile(x, y); };
    tool("Pintar");
    session.drag(cell(5, 9), cell(12, 9));
    session.frames(3);
    session.show("blocos pintados");
    const std::vector<uint16_t> painted = cells();
    CHECK(tile(5, 9) == 1 && tile(8, 9) == 1 && tile(12, 9) == 1 && tile(13, 9) == 0 && tile(5, 10) == 0);
    CHECK(scene.modified() && scene.undoLabel() && *scene.undoLabel() == "Pintar blocos");
    session.key(SDL_SCANCODE_Z, true);
    CHECK(cells() == before && !scene.modified());
    session.key(SDL_SCANCODE_Y, true);
    CHECK(cells() == painted);
    tool("Retângulo");
    session.drag(cell(6, 14), cell(9, 12));
    session.frames(3);
    CHECK(tile(6, 14) == 1 && tile(9, 12) == 1 && tile(7, 13) == 1 && tile(6, 12) == 1 && tile(10, 13) == 0 && tile(7, 11) == 0);
    tool("Apagar");
    session.drag(cell(5, 9), cell(12, 9));
    session.frames(3);
    CHECK(tile(5, 9) == 0 && tile(12, 9) == 0 && tile(7, 13) == 1);

    // Joga com o mapa ainda não salvo.
    session.key(SDL_SCANCODE_F5);
    session.frames(30);
    CHECK(session.editor.playing());
    session.show("jogando em 2D");
    session.key(SDL_SCANCODE_F5);
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified() && TilesLibrary(game / "assets").find(asset)->tile(7, 13) == 1);

    session.key(SDL_SCANCODE_W); // volta a escolher objetos
    session.click(cell(7, 13));
    CHECK(workspace.primary() && scene.world().has<Tiles>(scene.entity(workspace.primary())));
    session.key(SDL_SCANCODE_F);
    session.show("mapa inteiro");

    workspace.openRequest = "scenes/nova.json";
    session.frames(6);
    CHECK(!session.editor.viewport().flat());
    const size_t objects = scene.objectCount();
    workspace.tilesRequest = true;
    session.frames(3);
    session.show("criar mapa de blocos");
    session.key(SDL_SCANCODE_ESCAPE);
    workspace.createTiles({.name = "torre", .image = "pixel/tiles.png", .width = 20, .height = 10});
    CHECK(throws<std::runtime_error>([&] { workspace.createTiles({.name = "torre", .image = "pixel/tiles.png"}); }));
    CHECK(throws<std::runtime_error>([&] { workspace.createTiles({.name = "outra"}); }));
    CHECK(scene.objectCount() == objects + 1 && workspace.game.tiles.find(StringId("tiles/torre.tiles"))->columns() == 8);
    session.editor.viewport().setFlat(true);
    session.frames(3);
    session.show("mapa novo");
    useFile(workspace, "assets/pixel/cloud.png", kSceneRoot, {3, 4, 0}, true);
    session.frames(3);
    CHECK(scene.world().has<Sprite>(scene.entity(workspace.primary())));
    session.show("imagem na cena");
    useFile(workspace, "assets/videos/intro.avi", workspace.primary(), {});
    session.frames(3);
    CHECK(workspace.document.world().get<Video>(scene.entity(workspace.primary())).asset == StringId("videos/intro.avi"));
    session.show("vídeo em um objeto");
    session.key(SDL_SCANCODE_S, true);
    CHECK(!scene.modified());
    session.editor.viewport().setFlat(false);
    workspace.openRequest = "scenes/main.json";
    session.frames(6);
    ImGui::SetWindowFocus("Propriedades");
    session.frames(3);
    CHECK(workspace.file == "scenes/main.json");
}

// O mundo em partes: mostra o que há em cada uma, sem que vire parte da cena aberta.
void worldParts(Session& session) {
    Workspace& workspace = session.editor.workspace();
    workspace.openRequest = "scenes/world.json";
    session.frames(6);
    SceneDocument& scene = workspace.document;
    World& world = scene.world();
    const std::string original = scene.save();
    const auto contents = [&](ObjectId holder) {
        std::vector<Entity> found;
        world.each<const PartContent>([&](Entity entity, const PartContent& content) {
            if (content.holder == holder) found.push_back(entity);
        });
        return found;
    };
    const ObjectId middle = named(scene, "Parte 4 x 4"), side = named(scene, "Parte 5 x 4");
    CHECK(middle && side && contents(middle).size() > 60 && contents(side).size() > 5);
    CHECK(scene.objectCount() == 59);
    session.show("mundo em partes");

    // O clique no que há dentro escolhe a parte.
    workspace.select({side});
    session.frames(2);
    session.key(SDL_SCANCODE_F);
    workspace.select({});
    session.frames(3);
    const ImVec2 center = panel("Cena").GetCenter();
    session.click(center);
    session.frames(2);
    CHECK(workspace.primary() == side);
    ImGui::SetWindowFocus("Propriedades");
    session.show("parte escolhida");

    // O que há nela vai junto e volta ao desfazer.
    const auto ground = [&](ObjectId holder) {
        Vec3 place;
        for (const Entity entity : contents(holder))
            if (world.has<Terrain>(entity)) place = world.get<Transform>(entity).position;
        return place;
    };
    CHECK((ground(side) == Vec3{128, 0, 0}));
    const std::array moved{std::pair{side, Transform{.position = {130, 1, 0}}}};
    workspace.later([&] { scene.setTransforms(moved); });
    session.frames(2);
    CHECK((ground(side) == Vec3{130, 1, 0}));
    const size_t inside = contents(side).size();
    workspace.later([&] { scene.erase(std::array{side}); });
    session.frames(2);
    CHECK(contents(side).empty());
    session.key(SDL_SCANCODE_Z, true);
    session.key(SDL_SCANCODE_Z, true);
    session.frames(2);
    CHECK((contents(side).size() == inside && ground(side) == Vec3{128, 0, 0}));
    CHECK(scene.save() == original && !scene.modified());

    session.key(SDL_SCANCODE_F5);
    session.frames(40);
    CHECK(session.editor.playing());
    session.show("jogando no mundo");
    session.key(SDL_SCANCODE_F5);
    session.frames(3);

    // Abre a parte e volta.
    workspace.later([&] { openPart(workspace, side); });
    session.frames(6);
    CHECK(workspace.file == "scenes/world_4_3.json" && named(scene, "Terreno") != 0);
    session.show("parte aberta");
    workspace.openRequest = "scenes/nova.json";
    session.frames(6);
    useFile(workspace, "scenes/world_4_3.json", kSceneRoot, {0, 0, 0});
    session.frames(3);
    CHECK(world.has<WorldPart>(scene.entity(workspace.primary())) && contents(workspace.primary()).size() == inside);
    workspace.later([&] { workspace.document.undo(); });
    session.frames(3);
    CHECK(contents(workspace.primary()).empty() && !scene.modified());
    workspace.openRequest = "scenes/main.json";
    session.frames(6);
    CHECK(workspace.file == "scenes/main.json");
}

int main(int argc, char** argv) {
    // Com foco, o ImGui usaria a posição real do mouse quando ele está fora da janela.
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    // Cópia própria de cada build: os testes de várias configurações podem rodar juntos.
    const std::filesystem::path game = std::filesystem::absolute("editor_tests_files") / "demo";
    std::filesystem::remove_all(game.parent_path());
    std::filesystem::create_directories(game.parent_path());
    std::filesystem::copy(DEMO_GAME, game, std::filesystem::copy_options::recursive);
    {
        Session session(game);
        session.showing = argc > 1 && std::strcmp(argv[1], "--show") == 0;
        playDemoMenu(session);
        exportFromMenu(session, game.parent_path() / "export"); // antes de haver alterações a salvar
        selectParticles(session);
        reuseObjects(session, game);
        sculpt(session, game);
        paintTiles(session, game);
        worldParts(session);
        use(session, game / "scenes" / "main.json");
        createCar(session);
        chooseAnimation(session);
    }
    std::filesystem::remove_all(game.parent_path());
    return testResult();
}
