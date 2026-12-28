#include "editor.h"

#include "actions.h"
#include "inspector.h"

#include <engine/core/file.h>
#include <engine/gui_view/gui_view.h>
#include <engine/core/log.h>
#include <engine/platform/filesystem.h>
#include <exporter/exporter.h>

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder: arrumação inicial dos painéis
#include <imgui_stdlib.h>

#include <algorithm>
#include <exception>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr const char* kSaveDialog = "Salvar alterações?";
constexpr const char* kOverwriteDialog = "O arquivo mudou";
constexpr const char* kOpenDialog = "Abrir jogo";
constexpr const char* kExportDialog = "Exportar jogo";
constexpr const char* kNameDialog = "Nome do arquivo";
constexpr const char* kTerrainDialog = "Criar terreno";
constexpr const char* kTilesDialog = "Criar mapa de blocos";

template <class F>
void attempt(F&& action) {
    try {
        action();
    } catch (const std::exception& error) {
        log::error("{}", error.what());
    }
}

void arrangePanels(ImGuiID dock) {
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = dock;
    const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17f, nullptr, &center);
    const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28f, nullptr, &center);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.24f, nullptr, &center);
    ImGui::DockBuilderDockWindow("Objetos", left);
    ImGui::DockBuilderDockWindow("Propriedades", right);
    ImGui::DockBuilderDockWindow("Ambiente", right);
    ImGui::DockBuilderDockWindow("Terreno", right);
    ImGui::DockBuilderDockWindow("Blocos", right);
    ImGui::DockBuilderDockWindow("Arquivos", bottom);
    ImGui::DockBuilderDockWindow("Mensagens###Mensagens", bottom);
    ImGui::DockBuilderDockWindow("Cena", center);
    ImGui::DockBuilderFinish(dock);
}

bool beginDialog(const char* name) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    return ImGui::BeginPopupModal(name, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
}

} // namespace

Editor::PlayTest::PlayTest(Game source, rhi::Device& device, bool sound)
    : game(std::move(source)), host(game, HostConfig{}),
      view(game, host.connectLocal(), net::LoopbackIo::kPeer, 0, device, sound) {}

Editor::Project::Project(rhi::Device& device, const std::filesystem::path& root, Quality quality)
    : workspace(root), assets(root), fields(assets),
      renderer(makeRenderer(device, quality)) {}

TerrainSource Editor::Project::terrains() {
    return [this](StringId asset) { return workspace.game.terrains.find(asset); };
}

TilesSource Editor::Project::tiles() {
    return [this](StringId asset) { return workspace.game.tiles.find(asset); };
}

std::unique_ptr<SceneRenderer> Editor::Project::makeRenderer(rhi::Device& device, Quality quality) {
    return std::make_unique<SceneRenderer>(device, executableDir() / "shaders", workspace.game.root / "assets", graphicsOptions(quality),
                                           terrains(), tiles());
}

Editor::Editor(Window& window, rhi::Device& device, const std::filesystem::path& root, bool sound)
    : window_(window), device_(device), quality_(suggestedQuality(device)),
      project_(std::make_unique<Project>(device, root, quality_)), viewport_(device), sound_(sound) {
    viewport_.resetCamera(project_->workspace);
    log::info("Editando {}", project_->workspace.file);
}

// ---- quadro

void Editor::update(float seconds) {
    finishedPlay_.reset();
    elapsed_ = seconds;
    if (window_.shouldClose()) {
        window_.cancelClose();
        whenSaved([this] { finished_ = true; });
    }
    Workspace& workspace = project_->workspace;
    project_->assets.refresh();
    updatePlay(seconds);
    shortcuts();
    menu();
    panels(seconds);
    dialogs();

    if (!ImGui::IsAnyItemActive() && !viewport_.busy() && !painting()) workspace.document.endGesture();
    serveRequests();
    workspace.runPending(); // pode trocar a seleção, mas não o projeto
    project_->parts.update(workspace);
    if (workspace.primary() != revealed_) reveal(workspace.primary());
    if (const auto request = std::exchange(requested_, {})) attempt(request);
    updateTitle();
}

void Editor::render(rhi::CommandList& commands) {
    if (!viewport_.visible()) return;
    SceneRenderer& renderer = *project_->renderer;
    if (play_) {
        ClientSession& session = play_->view.session();
        renderer.animate(session.world(), play_->paused ? 0 : elapsed_, &session.physics(), session.sceneNumber());
        play_->view.showVideos(commands, renderer);
        stats_ = viewport_.render(commands, renderer, session.settings(), session.world(), play_->view.hidden());
    } else {
        SceneDocument& scene = project_->workspace.document;
        renderer.animate(scene.world(), elapsed_);
        renderer.setScreens({}); // os vídeos só tocam no teste
        stats_ = viewport_.render(commands, renderer, scene.settings(), scene.world(), {}, walkable());
    }
}

void Editor::showWalkable(bool show) {
    showWalkable_ = show;
    if (!show) walk_.reset();
}

std::span<const Instance> Editor::walkable() {
    if (!showWalkable_) return {};
    Workspace& workspace = project_->workspace;
    World& world = workspace.document.world();
    if (!walk_) walk_.emplace(world, collisionMeshes(workspace.game), project_->terrains(), project_->tiles());
    Character character;
    if (const Character* chosen = world.find<Character>(workspace.document.entity(workspace.primary()))) character = *chosen;
    else if (const Json* player = workspace.game.player.isObject() ? workspace.game.player.find("Character") : nullptr) {
        const auto number = [&](const char* name, float& value) {
            if (const Json* field = player->find(name)) value = static_cast<float>(field->number());
        };
        number("radius", character.radius);
        number("height", character.height);
    }
    const Camera& camera = viewport_.camera();
    return walk_->update(character, camera.position + camera.forward() * 25);
}

void Editor::reveal(ObjectId object) {
    revealed_ = object;
    project_->hierarchy.reveal(project_->workspace, object);
}

void Editor::updateTitle() {
    const Workspace& workspace = project_->workspace;
    std::string title = std::format("{}{} - {}", workspace.document.modified() ? "* " : "", workspace.game.name,
                                    toUtf8(workspace.game.root / fromUtf8(workspace.file)));
    if (title == title_) return;
    title_ = std::move(title);
    window_.setTitle(title_);
}

// ---- teste do jogo

void Editor::play() {
    stop();
    attempt([&] {
        play_ = std::make_unique<PlayTest>(project_->workspace.playable(lastScene_), device_, sound_);
        gameFocus_ = true;
        updatePlay(0);
        ImGui::SetWindowFocus("Cena");
    });
}

void Editor::stop() {
    if (!play_) return;
    finishedPlay_ = std::move(play_);
    gameFocus_ = false;
    window_.captureMouse(false);
}

void Editor::updatePlay(float seconds) {
    if (!play_) return;
    if (!play_->paused) play_->time += seconds;
    Input input = window_.input();
    viewport_.toImage(input.cursorX, input.cursorY);
    attempt([&] {
        play_->host.update(play_->time);
        play_->view.update(window_, gameFocus_ && !play_->paused ? &input : nullptr, play_->time);
    });
    if (play_->view.quitRequested()) return stop();
    if (play_->view.takeMatch()) log::warn("No teste do editor não se troca de partida: use o client");
    if (play_->view.session().closed()) {
        log::error("O teste terminou: {}", play_->view.session().closeReason());
        stop();
    }
}

// ---- comandos

void Editor::shortcuts() {
    const auto pressed = [](ImGuiKeyChord keys) { return ImGui::IsKeyChordPressed(keys); };
    if (pressed(ImGuiKey_F5)) return playing() ? stop() : play();
    if (play_) {
        if (pressed(ImGuiKey_Escape)) gameFocus_ = false;
        return;
    }
    if (painting()) return;
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_S)) save();
    if (ImGui::GetIO().WantTextInput || viewport_.flying() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
    Workspace& workspace = project_->workspace;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_Repeat))
        workspace.later([&workspace] { workspace.document.undo(); });
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_Repeat) ||
        ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, ImGuiInputFlags_Repeat))
        workspace.later([&workspace] { workspace.document.redo(); });
    if (pressed(ImGuiMod_Ctrl | ImGuiKey_D)) duplicateSelection(workspace);
    if (pressed(ImGuiKey_Delete)) deleteSelection(workspace);
    const auto tool = [&](ImGuiKey key, Tool value) {
        if (!pressed(key)) return;
        tools_.tool = value;
        releaseBrushes();
    };
    tool(ImGuiKey_W, Tool::Move);
    tool(ImGuiKey_E, Tool::Rotate);
    tool(ImGuiKey_R, Tool::Scale);
    if (pressed(ImGuiKey_Escape)) releaseBrushes();
    if (pressed(ImGuiKey_F)) viewport_.frame(workspace, *project_->renderer);
}

void Editor::releaseBrushes() {
    terrain_.release();
    tiles_.release();
}

void Editor::menu() {
    if (!ImGui::BeginMainMenuBar()) return;
    Workspace& workspace = project_->workspace;
    const SceneDocument& scene = workspace.document;
    if (ImGui::BeginMenu("Arquivo")) {
        if (ImGui::MenuItem("Abrir jogo...")) askOpen_ = true;
        if (ImGui::BeginMenu("Abrir cena ou objeto")) {
            for (const char* folder : {"scenes", "objects"}) {
                const std::vector<std::string> files = project_->assets.inFolder(folder, ".json");
                if (files.empty()) continue;
                ImGui::SeparatorText(std::string_view(folder) == "scenes" ? "Cenas" : "Objetos reutilizáveis");
                for (const std::string& name : files) {
                    const std::string file = std::format("{}/{}", folder, name);
                    ImGui::PushID(folder);
                    if (ImGui::MenuItem(name.c_str(), nullptr, file == workspace.file)) workspace.openRequest = file;
                    ImGui::PopID();
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Nova cena...")) {
            naming_ = Naming::Scene;
            newName_ = "nova-cena";
            askName_ = true;
        }
        if (ImGui::MenuItem("Salvar", "Ctrl+S", false, !play_)) save();
        if (ImGui::MenuItem("Exportar jogo...")) askExport();
        if (ImGui::MenuItem("Recarregar modelos e texturas"))
            requested_ = [this] { project_->renderer = project_->makeRenderer(device_, quality_); };
        ImGui::Separator();
        if (ImGui::MenuItem("Sair")) whenSaved([this] { finished_ = true; });
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Editar", !play_)) {
        const std::string* undo = scene.undoLabel();
        const std::string* redo = scene.redoLabel();
        if (ImGui::MenuItem(undo ? ("Desfazer: " + *undo).c_str() : "Desfazer", "Ctrl+Z", false, undo != nullptr))
            workspace.later([&workspace] { workspace.document.undo(); });
        if (ImGui::MenuItem(redo ? ("Refazer: " + *redo).c_str() : "Refazer", "Ctrl+Y", false, redo != nullptr))
            workspace.later([&workspace] { workspace.document.redo(); });
        ImGui::Separator();
        const bool any = !workspace.selection().empty();
        if (ImGui::MenuItem("Duplicar", "Ctrl+D", false, any)) duplicateSelection(workspace);
        if (ImGui::MenuItem("Apagar", "Delete", false, any)) deleteSelection(workspace);
        if (ImGui::MenuItem("Aproximar da seleção", "F", false, any)) viewport_.frame(workspace, *project_->renderer);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Criar", !play_)) {
        createMenu(workspace, kSceneRoot, viewport_.insertPoint());
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Exibir")) { // só neste programa; não faz parte do jogo
        ImGui::SeparatorText("Qualidade dos gráficos");
        const auto level = [&](const char* label, Quality quality) {
            if (ImGui::MenuItem(label, nullptr, quality_ == quality)) setQuality(quality);
        };
        level("Baixa", Quality::Low);
        level("Média", Quality::Medium);
        level("Alta", Quality::High);
        ImGui::Separator();
        if (ImGui::MenuItem("Onde dá para andar", nullptr, showWalkable_, !play_)) showWalkable(!showWalkable_);
        ImGui::SetItemTooltip("O chão que o personagem escolhido alcança; sem nenhum, o jogador");
        ImGui::EndMenu();
    }
    toolbar();
    ImGui::EndMainMenuBar();
}

void Editor::setQuality(Quality quality) {
    quality_ = quality;
    project_->renderer->setOptions(graphicsOptions(quality));
}

void Editor::toolbar() {
    ImGui::Separator();
    ImGui::BeginDisabled(playing());
    const auto tool = [&](const char* label, Tool value, const char* tip) {
        if (ImGui::MenuItem(label, nullptr, tools_.tool == value && !terrain_.active() && !tiles_.active())) {
            tools_.tool = value;
            releaseBrushes();
        }
        ImGui::SetItemTooltip("%s", tip);
    };
    tool("Mover", Tool::Move, "W");
    tool("Girar", Tool::Rotate, "E");
    tool("Escala", Tool::Scale, "R");
    ImGui::Separator();
    if (ImGui::MenuItem("Eixos do objeto", nullptr, tools_.local)) tools_.local = !tools_.local;
    if (ImGui::MenuItem("Encaixe", nullptr, tools_.snap)) tools_.snap = !tools_.snap;
    ImGui::SetItemTooltip("Anda em passos fixos. Botão direito: tamanho dos passos");
    if (ImGui::BeginPopupContextItem("encaixe")) {
        ImGui::DragFloat("Mover", &tools_.moveSnap, 0.05f, 0.01f, 100, "%.2f");
        ImGui::DragFloat("Girar (graus)", &tools_.turnSnap, 1, 1, 180, "%.0f");
        ImGui::DragFloat("Escala", &tools_.scaleSnap, 0.01f, 0.01f, 10, "%.2f");
        ImGui::EndPopup();
    }
    if (ImGui::MenuItem("2D", nullptr, viewport_.flat())) viewport_.setFlat(!viewport_.flat());
    ImGui::SetItemTooltip("Vê a cena de frente, sem perspectiva. O botão direito ou o do meio desliza; a roda aproxima");
    ImGui::EndDisabled();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_Text, play_ ? ImVec4(1, 0.5f, 0.45f, 1) : ImVec4(0.5f, 0.95f, 0.5f, 1));
    const bool toggle = ImGui::MenuItem(play_ ? "Parar (F5)" : "Jogar (F5)");
    ImGui::PopStyleColor();
    if (play_ && !toggle) {
        if (ImGui::MenuItem("Pausar", nullptr, play_->paused)) play_->paused = !play_->paused;
        ImGui::TextDisabled(gameFocus_ ? "Esc solta o mouse e o teclado" : "Clique na cena para jogar");
    }
    if (toggle) playing() ? stop() : play();

    const std::string numbers = std::format("{:.0f} FPS  {} objetos", ImGui::GetIO().Framerate, stats_.instances);
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(numbers.c_str()).x - ImGui::GetStyle().FramePadding.x * 2);
    ImGui::TextDisabled("%s", numbers.c_str());
}

// ---- painéis

void Editor::panels(float seconds) {
    const ImGuiID dock = ImGui::GetID("painéis");
    if (!ImGui::DockBuilderGetNode(dock)) arrangePanels(dock);
    ImGui::DockSpaceOverViewport(dock);
    Workspace& workspace = project_->workspace;

    const bool terrainWasActive = terrain_.active();
    ImGui::BeginDisabled(playing()); // o teste usa uma cópia: mudanças aqui não apareceriam nele
    if (ImGui::Begin("Objetos")) project_->hierarchy.draw(workspace, viewport_.insertPoint());
    ImGui::End();
    if (ImGui::Begin("Propriedades")) drawInspector(workspace, project_->fields, *project_->renderer);
    ImGui::End();
    if (ImGui::Begin("Ambiente")) drawEnvironment(workspace, project_->fields);
    ImGui::End();
    if (ImGui::Begin("Terreno")) terrain_.panel(workspace);
    ImGui::End();
    if (ImGui::Begin("Blocos")) tiles_.panel(workspace, *project_->renderer, project_->assets);
    ImGui::End();
    if (terrain_.active() && tiles_.active()) (terrainWasActive ? terrain_.release() : tiles_.release()); // o último escolhido
    ImGui::EndDisabled();

    if (ImGui::Begin("Arquivos")) filesPanel();
    ImGui::End();
    const std::string messages = console_.errors() ? std::format("Mensagens ({} erros)###Mensagens", console_.errors())
                                                   : "Mensagens###Mensagens";
    if (ImGui::Begin(messages.c_str())) console_.draw();
    ImGui::End();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool shown = ImGui::Begin("Cena");
    ImGui::PopStyleVar();
    if (shown) {
        const Camera* camera = play_ ? &play_->view.camera() : nullptr;
        viewport_.draw(workspace, *project_->renderer, window_, tools_, terrain_, tiles_, camera, seconds);
        if (play_ && viewport_.visible())
            play_->view.drawScreens(viewport_.corner(), viewport_.size(),
                                    [&](Entity entity) { return project_->renderer->animation().shiftOf(entity); });
        else if (viewport_.visible())
            GuiView::drawLabels(workspace.document.world(), viewport_.camera(), {}, viewport_.corner(), viewport_.size());
    } else {
        viewport_.hide();
    }
    ImGui::End();
    if (viewport_.clicked()) gameFocus_ = playing();
    else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) gameFocus_ = false;
}

void Editor::filesPanel() {
    ImGui::TextDisabled("Arraste para a cena ou para um objeto. Dois cliques abrem: cenas e objetos aqui, o resto no programa padrão.");
    ImGui::BeginChild("lista");
    const std::filesystem::path& root = project_->assets.root();
    std::string folder;
    bool open = true;
    for (const std::string& file : project_->assets.files()) { // em ordem, então agrupados por pasta
        const size_t slash = file.rfind('/');
        const std::string current = slash == std::string::npos ? "" : file.substr(0, slash);
        if (current != folder) {
            folder = current;
            open = ImGui::CollapsingHeader(folder.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        }
        if (!open && !current.empty()) continue;
        ImGui::PushID(file.c_str());
        ImGui::Selectable(slash == std::string::npos ? file.c_str() : file.c_str() + slash + 1);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (extensionOf(file) == ".json" && (file.starts_with("scenes/") || file.starts_with("objects/")))
                project_->workspace.openRequest = file;
            else if (extensionOf(file) != ".terrain" && extensionOf(file) != ".tiles") attempt([&] { openExternally(root / fromUtf8(file)); });
        }
        if (!play_ && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kFilePayload, file.c_str(), file.size() + 1);
            ImGui::TextUnformatted(file.c_str());
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// ---- arquivo

void Editor::open(const std::filesystem::path& root) {
    auto next = std::make_unique<Project>(device_, root, quality_); // se falhar, o jogo atual continua aberto
    stop();
    walk_.reset(); // olha para o mundo do projeto
    terrain_.reset();
    tiles_.reset();
    project_ = std::move(next);
    lastScene_.clear();
    viewport_.resetCamera(project_->workspace);
    revealed_ = 0;
    log::info("Editando {}", project_->workspace.file);
}

void Editor::openFile(const std::string& file) {
    Project& project = *project_;
    Workspace next(project.workspace.game.root, file); // se falhar, o atual continua aberto
    stop();
    if (!project.workspace.editingObject()) lastScene_ = project.workspace.file.substr(project.workspace.file.find('/') + 1);
    walk_.reset();
    terrain_.reset();
    tiles_.reset();
    project.workspace = std::move(next);
    project.hierarchy = {};
    project.parts = {}; // o que elas mostravam foi com o mundo anterior
    viewport_.resetCamera(project.workspace);
    revealed_ = 0;
    if (project.workspace.editingObject()) {
        project.workspace.select({project.workspace.document.children(kSceneRoot).front()});
        viewport_.frame(project.workspace, *project.renderer);
    }
    log::info("Editando {}", file);
}

void Editor::serveRequests() {
    Workspace& workspace = project_->workspace;
    if (const std::string file = std::exchange(workspace.openRequest, {}); !file.empty() && file != workspace.file)
        whenSaved([this, file] { requested_ = [this, file] { openFile(file); }; });
    if (const ObjectId object = std::exchange(workspace.reuseRequest, 0); workspace.document.exists(object) && object != 0) {
        naming_ = Naming::Object;
        reusing_ = object;
        newName_ = suggestedFileName(workspace.document.name(object));
        askName_ = true;
    }
    if (std::exchange(workspace.terrainRequest, false)) askTerrain_ = true;
    if (std::exchange(workspace.tilesRequest, false)) askTiles_ = true;
}

void Editor::terrainDialog() {
    if (std::exchange(askTerrain_, false)) {
        nameError_.clear();
        ImGui::OpenPopup(kTerrainDialog);
    }
    if (!beginDialog(kTerrainDialog)) return;
    ImGui::TextUnformatted("O arquivo fica na pasta assets/terrains. Relevo e pintura podem mudar depois; o tamanho, não.");
    const float width = ImGui::GetFontSize() * 16;
    ImGui::SetNextItemWidth(width);
    ImGui::InputText("Nome", &newTerrain_.name);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("Quadrados por lado", std::format("{}", newTerrain_.side).c_str())) {
        for (uint32_t side = 64; side <= 2048; side *= 2)
            if (ImGui::Selectable(std::format("{}", side).c_str(), side == newTerrain_.side)) newTerrain_.side = side;
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Mais quadrados, mais detalhe e arquivo maior");
    ImGui::SetNextItemWidth(width);
    ImGui::DragFloat("Tamanho de cada um", &newTerrain_.cell, 0.01f, 0.1f, 10, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Text("Tamanho total: %.0f x %.0f", static_cast<float>(newTerrain_.side) * newTerrain_.cell, static_cast<float>(newTerrain_.side) * newTerrain_.cell);
    ImGui::Checkbox("Com morros", &newTerrain_.hills);
    if (newTerrain_.hills) {
        ImGui::SetNextItemWidth(width);
        ImGui::DragFloat("Altura dos morros", &newTerrain_.height, 0.1f, 1, 500, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(width);
        ImGui::InputScalar("Sorteio", ImGuiDataType_U32, &newTerrain_.seed);
        ImGui::SetItemTooltip("Outro número, outros morros");
    }
    if (!nameError_.empty()) ImGui::TextColored({1, 0.5f, 0.45f, 1}, "%s", nameError_.c_str());
    if (ImGui::Button("Criar")) {
        project_->workspace.later([this] {
            try {
                project_->workspace.createTerrain(newTerrain_);
                project_->assets.rescan();
                terrainDone_ = true;
            } catch (const std::exception& error) {
                nameError_ = error.what();
            }
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape) || std::exchange(terrainDone_, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void Editor::tilesDialog() {
    if (std::exchange(askTiles_, false)) {
        nameError_.clear();
        ImGui::OpenPopup(kTilesDialog);
    }
    if (!beginDialog(kTilesDialog)) return;
    ImGui::TextUnformatted("O arquivo fica na pasta assets/tiles. A imagem tem todos os blocos, do mesmo tamanho, sem espaço entre eles.");
    const float width = ImGui::GetFontSize() * 16;
    ImGui::SetNextItemWidth(width);
    ImGui::InputText("Nome", &newTiles_.name);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("Imagem", newTiles_.image.empty() ? "(escolha um PNG)" : newTiles_.image.c_str())) {
        for (const std::string& file : project_->assets.inFolder("assets", ".png"))
            if (ImGui::Selectable(file.c_str(), file == newTiles_.image)) newTiles_.image = file;
        ImGui::EndCombo();
    }
    const auto number = [&](const char* label, uint32_t& value, uint32_t most) {
        const uint32_t least = 1;
        ImGui::SetNextItemWidth(width);
        ImGui::DragScalar(label, ImGuiDataType_U32, &value, 0.2f, &least, &most, nullptr, ImGuiSliderFlags_AlwaysClamp);
    };
    number("Pontos por bloco", newTiles_.tileSize, 1024);
    ImGui::SetItemTooltip("O lado de cada bloco na imagem, como 16 ou 32");
    number("Largura do mapa", newTiles_.width, TileMapData::kMaxSide);
    number("Altura do mapa", newTiles_.height, TileMapData::kMaxSide);
    ImGui::SetItemTooltip("Em casas. Pode mudar depois");
    if (!nameError_.empty()) ImGui::TextColored({1, 0.5f, 0.45f, 1}, "%s", nameError_.c_str());
    if (ImGui::Button("Criar")) {
        project_->workspace.later([this] {
            try {
                project_->workspace.createTiles(newTiles_);
                project_->assets.rescan();
                viewport_.setFlat(true);
                viewport_.frame(project_->workspace, *project_->renderer);
                tilesDone_ = true;
            } catch (const std::exception& error) {
                nameError_ = error.what();
            }
        });
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape) || std::exchange(tilesDone_, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// Cria uma cena ou um objeto reutilizável com o nome digitado.
void Editor::nameDialog() {
    if (std::exchange(askName_, false)) {
        nameError_.clear();
        ImGui::OpenPopup(kNameDialog);
    }
    if (!beginDialog(kNameDialog)) return;
    ImGui::TextUnformatted(naming_ == Naming::Scene ? "A cena nova fica na pasta scenes."
                                                    : "O original fica na pasta objects, e este objeto vira a primeira cópia dele.");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 20);
    const bool enter = ImGui::InputText(".json", &newName_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (!nameError_.empty()) ImGui::TextColored({1, 0.5f, 0.45f, 1}, "%s", nameError_.c_str());
    if (ImGui::Button("Criar") || enter) {
        try {
            const std::string name = newName_ + ".json";
            Workspace& workspace = project_->workspace;
            if (naming_ == Naming::Object) {
                workspace.makeReusable(reusing_, name);
            } else {
                createScene(workspace.game.root, name);
                workspace.openRequest = "scenes/" + name;
            }
            project_->assets.rescan();
            ImGui::CloseCurrentPopup();
        } catch (const std::exception& error) {
            nameError_ = error.what();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void Editor::save() {
    if (play_) return;
    if (project_->workspace.changedOutside()) askOverwrite_ = true;
    else attempt([&] { project_->workspace.save(); });
}

void Editor::whenSaved(std::function<void()> action) {
    if (!project_->workspace.document.modified()) return action();
    afterSaving_ = std::move(action);
    askSave_ = true;
}

void Editor::askExport(const std::filesystem::path& output) {
    if (!output.empty()) exportPath_ = toUtf8(output);
    whenSaved([this] { askExport_ = true; }); // exporta o que está no disco
}

void Editor::exportDialog() {
    if (std::exchange(askExport_, false)) {
        const std::filesystem::path games = project_->workspace.game.root.parent_path();
        if (exportPath_.empty()) exportPath_ = toUtf8((games.filename() == "games" ? games.parent_path() : games) / "export");
        exportMessage_.clear();
        exported_.clear();
        ImGui::OpenPopup(kExportDialog);
    }
    if (!beginDialog(kExportDialog)) return;
    ImGui::TextUnformatted("Cria uma pasta com tudo que o jogo precisa para abrir em outro computador.");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 30);
    ImGui::InputText("Criar em", &exportPath_);
    ImGui::Checkbox("Incluir o servidor dedicado", &exportServer_);
    if (!exportMessage_.empty()) {
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 38);
        ImGui::TextUnformatted(exportMessage_.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Separator();
    if (ImGui::Button("Exportar")) {
        exported_.clear();
        try {
            const ExportResult result = exportGame({.game = project_->workspace.game.root,
                                                    .output = fromUtf8(exportPath_),
                                                    .server = exportServer_});
            exported_ = result.folder;
            exportMessage_ = std::format("Pronto: {} arquivos, {:.1f} MB. Compacte a pasta para enviar o jogo.", result.files,
                                         static_cast<double>(result.bytes) / (1 << 20));
            for (const std::string& warning : result.warnings) exportMessage_ += "\nAviso: " + warning;
            log::info("Jogo exportado: {}", toUtf8(result.program));
        } catch (const std::exception& error) {
            exportMessage_ = error.what();
            log::error("Exportação: {}", error.what());
        }
    }
    ImGui::SameLine();
    if (!exported_.empty()) {
        if (ImGui::Button("Abrir a pasta")) attempt([&] { openExternally(exported_); });
        ImGui::SameLine();
    }
    if (ImGui::Button("Fechar") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void Editor::dialogs() {
    exportDialog();
    nameDialog();
    terrainDialog();
    tilesDialog();
    if (std::exchange(askSave_, false)) ImGui::OpenPopup(kSaveDialog);
    if (std::exchange(askOverwrite_, false)) ImGui::OpenPopup(kOverwriteDialog);
    if (std::exchange(askOpen_, false)) {
        openPath_ = toUtf8(project_->workspace.game.root);
        ImGui::OpenPopup(kOpenDialog);
    }

    std::function<void()> action; // executada no fim: pode trocar o projeto
    if (beginDialog(kSaveDialog)) {
        ImGui::TextUnformatted("Há alterações que ainda não foram salvas.");
        if (ImGui::Button("Salvar")) {
            if (project_->workspace.changedOutside()) {
                askOverwrite_ = true;
            } else {
                attempt([&] {
                    project_->workspace.save();
                    action = std::exchange(afterSaving_, {});
                });
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Não salvar")) {
            action = std::exchange(afterSaving_, {});
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            afterSaving_ = {};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (beginDialog(kOverwriteDialog)) {
        ImGui::TextUnformatted("Outro programa alterou este arquivo. Salvar por cima apaga essa alteração.");
        if (ImGui::Button("Salvar por cima")) {
            attempt([&] {
                project_->workspace.save();
                action = std::exchange(afterSaving_, {});
            });
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            afterSaving_ = {};
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (beginDialog(kOpenDialog)) {
        ImGui::TextUnformatted("Jogos na mesma pasta:");
        std::error_code error;
        std::optional<std::filesystem::path> chosen;
        for (const auto& entry : std::filesystem::directory_iterator(project_->workspace.game.root.parent_path(), error)) {
            std::error_code ignored;
            if (std::filesystem::exists(entry.path() / "game.json", ignored) &&
                ImGui::Selectable(toUtf8(entry.path().filename()).c_str()))
                chosen = entry.path();
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 30);
        ImGui::InputText("Pasta", &openPath_);
        if (ImGui::Button("Abrir")) chosen = fromUtf8(openPath_);
        ImGui::SameLine();
        if (ImGui::Button("Cancelar") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        if (chosen) {
            action = [this, root = *chosen] { whenSaved([this, root] { open(root); }); };
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (action) requested_ = std::move(action);
}

} // namespace eng
