#include "inspector.h"

#include "actions.h"

#include <engine/physics/body.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace eng {
namespace {

bool beginFields(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings)) return false;
    ImGui::TableSetupColumn("nome", ImGuiTableColumnFlags_WidthStretch, 0.38f);
    ImGui::TableSetupColumn("valor", ImGuiTableColumnFlags_WidthStretch, 0.62f);
    return true;
}

// Com vários objetos, um Vec3 muda só no eixo mexido: os outros eixos são de cada um.
Json valueFor(const Json& before, const Json& after, const Json& own) {
    if (!before.isArray() || before.items().size() != 3 || !own.isArray()) return after;
    Json result = Json::array();
    for (size_t i = 0; i < 3; ++i) result.push(before.at(i) == after.at(i) ? own.at(i) : after.at(i));
    return result;
}

void editFields(Workspace& workspace, FieldEditor& editor, const ComponentType& type, ObjectId primary) {
    SceneDocument& scene = workspace.document;
    if (type.fields.empty() || !beginFields(type.name.c_str())) return;
    const void* data = type.data(scene.world(), scene.entity(primary));
    for (const fields::Field& field : type.fields) {
        const std::optional<Json> changed = editor.edit(type.name, field, data);
        if (!changed) continue;
        workspace.later([&scene, &type, name = field.name, value = *changed, primary, objects = workspace.selection()] {
            const Json before = type.saveJson(scene.world(), scene.entity(primary)).at(name);
            std::vector<std::pair<ObjectId, Json>> values;
            for (const ObjectId object : objects) {
                const Entity entity = scene.entity(object);
                if (!type.has(scene.world(), entity)) continue;
                values.emplace_back(object, valueFor(before, value, type.saveJson(scene.world(), entity).at(name)));
            }
            scene.setField(values, type, name);
        });
    }
    ImGui::EndTable();
}

// Erros comuns que só apareceriam ao jogar.
void bodyAdvice(Workspace& workspace, const Body& body, ObjectId object) {
    const SceneDocument& scene = workspace.document;
    if (body.motion == StringId("static")) return;
    const ImVec4 color(1, 0.8f, 0.35f, 1);
    if (!scene.world().has<Networked>(scene.entity(object))) {
        ImGui::TextColored(color, "Um corpo que se move precisa mudar pela rede.");
        if (ImGui::SmallButton("Corrigir"))
            workspace.later([&workspace] { workspace.document.setNetworked(workspace.selection(), true); });
    }
    if (body.motion == StringId("dynamic") && scene.parent(object) != kSceneRoot)
        ImGui::TextColored(color, "Um corpo \"dynamic\" não pode ficar dentro de um grupo.");
}

// O modelo de quem segura, para um objeto preso; senão, o próprio.
const Rig* rigFor(Workspace& workspace, SceneRenderer& renderer, ObjectId object, bool attached) {
    const SceneDocument& scene = workspace.document;
    const Model* model = workspace.document.world().find<Model>(scene.entity(attached ? scene.parent(object) : object));
    return model ? renderer.rig(model->asset) : nullptr;
}

void copyHeader(Workspace& workspace, ObjectId object) {
    const std::string& original = workspace.document.original(object);
    ImGui::TextColored({0.55f, 0.80f, 1, 1}, "Cópia de %s", original.c_str());
    if (ImGui::SmallButton("Abrir o original")) workspace.openRequest = "objects/" + original;
    ImGui::SameLine();
    if (ImGui::SmallButton("Separar do original"))
        workspace.later([&workspace] { workspace.document.unlink(workspace.selection()); });
}

// O que a cópia tem de diferente continua como está quando o original muda.
void revertButton(Workspace& workspace, const ComponentType& type, const char* text) {
    ImGui::PushID(&type);
    ImGui::TextDisabled("%s", text);
    ImGui::SameLine();
    if (ImGui::SmallButton("Voltar ao original"))
        workspace.later([&workspace, &type] { workspace.document.revert(workspace.selection(), type); });
    ImGui::PopID();
}

} // namespace

void drawInspector(Workspace& workspace, FieldEditor& editor, SceneRenderer& renderer) {
    SceneDocument& scene = workspace.document;
    const ObjectId primary = workspace.primary();
    if (primary == kSceneRoot) {
        ImGui::TextDisabled("Nenhum objeto selecionado");
        return;
    }
    const Entity entity = scene.entity(primary);
    ImGui::PushID(static_cast<int>(primary)); // um texto em edição não passa para outro objeto
    if (workspace.selection().size() > 1) ImGui::TextDisabled("%zu objetos: muda todos", workspace.selection().size());

    if (!scene.original(primary).empty()) copyHeader(workspace, primary);

    // Só existe quando preenchido: a lista mostra um nome descritivo no lugar.
    const ComponentType& nameType = *scene.registry().find("Name");
    static const Name kNoName;
    const Name* name = scene.world().find<Name>(entity);
    if (beginFields("nome")) {
        if (const auto changed = editor.edit("Name", nameType.fields.front(), name ? name : &kNoName))
            workspace.later([&workspace, &nameType, text = changed->string()] {
                std::optional<Json> value;
                if (!text.empty()) {
                    value = Json::object();
                    value->set("value", text);
                }
                workspace.document.setComponent(workspace.selection(), nameType, value);
            });
        ImGui::EndTable();
    }
    bool networked = scene.world().has<Networked>(entity);
    if (ImGui::Checkbox("Muda pela rede", &networked))
        workspace.later([&workspace, networked] { workspace.document.setNetworked(workspace.selection(), networked); });
    ImGui::SetItemTooltip("O servidor mantém este objeto igual para todos os jogadores.\n"
                          "Ligue em tudo que se move, muda ou some durante o jogo.");

    for (const ComponentType& type : scene.registry().types()) {
        if (&type == &nameType || !type.has(scene.world(), entity)) continue;
        ImGui::PushID(type.name.c_str());
        bool keep = true;
        const bool open = ImGui::CollapsingHeader(componentLabel(type.name), type.name == "Transform" ? nullptr : &keep,
                                                  ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::SetItemTooltip("%s", type.name.c_str());
        editor.setRig(rigFor(workspace, renderer, primary, type.name == "Attachment"));
        if (open) editFields(workspace, editor, type, primary);
        if (open && type.name != "Transform" && scene.differs(primary, type)) revertButton(workspace, type, "Diferente");
        if (open && type.name == "Part" && ImGui::Button("Abrir a parte")) openPart(workspace, primary);
        if (open && type.name == "Body") bodyAdvice(workspace, scene.world().get<Body>(entity), primary);
        if (!keep)
            workspace.later([&workspace, &type] {
                workspace.document.setComponent(workspace.selection(), type, std::nullopt);
            });
        ImGui::PopID();
    }

    for (const ComponentType& type : scene.registry().types())
        if (!type.has(scene.world(), entity) && scene.differs(primary, type))
            revertButton(workspace, type, std::format("Sem {}", componentLabel(type.name)).c_str());

    ImGui::Spacing();
    if (ImGui::Button("Acrescentar componente", {-FLT_MIN, 0})) ImGui::OpenPopup("componentes");
    if (ImGui::BeginPopup("componentes")) {
        for (const ComponentType& type : scene.registry().types()) {
            if (type.has(scene.world(), entity) || type.name == "Player" || type.name == "Camera" || type.name == "Name" ||
                type.name == "Moving" || type.name == "Seated" || type.name == "Driving" || type.name == "Broken" ||
                type.name == "Leap" || type.name == "Pose" || type.name == "Shapes" || type.name == "Tints")
                continue; // a engine e os scripts os põem durante a partida
            if (ImGui::MenuItem(componentLabel(type.name), type.name.c_str()))
                workspace.later([&workspace, &type] {
                    std::vector<ObjectId> missing;
                    for (const ObjectId object : workspace.selection())
                        if (!type.has(workspace.document.world(), workspace.document.entity(object))) missing.push_back(object);
                    workspace.document.setComponent(missing, type, Json::object());
                });
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void drawEnvironment(Workspace& workspace, FieldEditor& editor) {
    static const std::vector<fields::Field> kFields = fields::describe<SceneSettings>();
    if (workspace.editingObject()) {
        ImGui::TextWrapped("O ambiente é de cada cena. Este arquivo é de um objeto reutilizável.");
        return;
    }
    const SceneSettings& settings = workspace.document.settings();
    if (!beginFields("ambiente")) return;
    for (const fields::Field& field : kFields) {
        const std::optional<Json> changed = editor.edit("SceneSettings", field, &settings);
        if (!changed) continue;
        workspace.later([&workspace, name = field.name, value = *changed] {
            Json all = fields::save(workspace.document.settings());
            all.set(name, value);
            SceneSettings result;
            fields::load(all, result);
            workspace.document.setSettings(result);
        });
    }
    ImGui::EndTable();
}

} // namespace eng
