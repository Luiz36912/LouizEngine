#include "hierarchy.h"

#include "actions.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <iterator>

namespace eng {
namespace {

constexpr const char* kObjectPayload = "OBJETOS"; // arrasta a seleção

std::string lowered(std::string text) { // só ASCII: basta para procurar
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

} // namespace

void Hierarchy::reveal(const Workspace& workspace, ObjectId object) {
    if (!workspace.document.exists(object) || object == kSceneRoot) return;
    reveal_ = object;
    for (ObjectId above = workspace.document.parent(object); above != kSceneRoot; above = workspace.document.parent(above))
        open_.insert(above);
}

void Hierarchy::collect(const SceneDocument& scene, ObjectId parent, int depth) {
    for (const ObjectId object : scene.children(parent)) {
        const bool searching = !filter_.empty();
        if (!searching || lowered(scene.name(object)).find(lowered(filter_)) != std::string::npos)
            rows_.push_back({object, searching ? 0 : depth});
        if (searching || open_.contains(object)) collect(scene, object, depth + 1);
    }
}

void Hierarchy::draw(Workspace& workspace, Vec3 insertPoint) {
    if (ImGui::Button("Criar")) ImGui::OpenPopup("criar");
    if (ImGui::BeginPopup("criar")) {
        createMenu(workspace, kSceneRoot, insertPoint);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##procurar", "Procurar", &filter_);

    rows_.clear();
    collect(workspace.document, kSceneRoot, 0);
    if (ImGui::BeginChild("lista")) {
        const float height = ImGui::GetTextLineHeightWithSpacing();
        if (reveal_ != 0) {
            const auto found = std::ranges::find(rows_, reveal_, &Row::object);
            const float y = static_cast<float>(found - rows_.begin()) * height;
            const bool visible = y >= ImGui::GetScrollY() && y + height <= ImGui::GetScrollY() + ImGui::GetWindowHeight();
            if (found != rows_.end() && !visible) ImGui::SetScrollY(y - ImGui::GetWindowHeight() / 2);
            reveal_ = 0;
        }
        ImGuiListClipper clipper; // só monta as linhas à vista: a cena pode ter milhares
        clipper.Begin(static_cast<int>(rows_.size()), height);
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                drawRow(workspace, rows_[static_cast<size_t>(i)], static_cast<size_t>(i), insertPoint);
        clipper.End();

        // O espaço vazio no fim: clicar limpa a seleção; soltar leva para fora dos grupos.
        const ImVec2 rest = ImGui::GetContentRegionAvail();
        ImGui::InvisibleButton("vazio", {std::max(rest.x, 1.0f), std::max(rest.y, height)});
        if (ImGui::IsItemClicked()) workspace.later([&workspace] { workspace.select({}); });
        if (ImGui::BeginDragDropTarget()) {
            if (ImGui::AcceptDragDropPayload(kObjectPayload))
                workspace.later([&workspace] { workspace.document.move(workspace.selection(), kSceneRoot); });
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::EndChild();
}

void Hierarchy::drawRow(Workspace& workspace, const Row& row, size_t position, Vec3 insertPoint) {
    const SceneDocument& scene = workspace.document;
    const ObjectId object = row.object;
    const bool group = filter_.empty() && !scene.children(object).empty();
    ImGui::PushID(static_cast<int>(object));
    ImGui::Indent(static_cast<float>(row.depth) * ImGui::GetStyle().IndentSpacing + 1);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                               ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
    if (!group) flags |= ImGuiTreeNodeFlags_Leaf;
    const bool selected = workspace.selected(object);
    if (selected) {
        flags |= ImGuiTreeNodeFlags_Selected;
        ImGui::PushStyleColor(ImGuiCol_Header, {0.20f, 0.38f, 0.62f, 1});
    }
    ImGui::SetNextItemOpen(open_.contains(object));
    // Linhas encostadas, sem vão onde soltar não faria nada; a altura total é a mesma.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.y;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {style.FramePadding.x, gap / 2});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {style.ItemSpacing.x, 0});
    const bool copy = !scene.original(object).empty();
    if (copy) ImGui::PushStyleColor(ImGuiCol_Text, {0.55f, 0.80f, 1, 1});
    ImGui::TreeNodeEx("##objeto", flags, "%s", scene.name(object).c_str());
    if (copy) ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (selected) ImGui::PopStyleColor();
    if (group && ImGui::IsItemToggledOpen()) {
        if (!open_.erase(object)) open_.insert(object);
    } else if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::GetDragDropPayload()) {
        click(workspace, object, position);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openPart(workspace, object);

    if (ImGui::BeginPopupContextItem("menu")) {
        if (!workspace.selected(object)) workspace.later([&workspace, object] { workspace.select({object}); });
        if (ImGui::BeginMenu("Criar dentro", scene.original(object).empty())) {
            createMenu(workspace, object, insertPoint);
            ImGui::EndMenu();
        }
        reuseMenu(workspace, object);
        if (ImGui::MenuItem("Duplicar", "Ctrl+D")) duplicateSelection(workspace);
        if (ImGui::MenuItem("Apagar", "Delete")) deleteSelection(workspace);
        ImGui::EndPopup();
    }
    if (ImGui::BeginDragDropSource()) {
        if (!workspace.selected(object)) workspace.select({object});
        ImGui::SetDragDropPayload(kObjectPayload, nullptr, 0);
        ImGui::Text("%zu objeto(s)", workspace.selection().size());
        ImGui::EndDragDropSource();
    }
    acceptDrop(workspace, row, insertPoint);

    ImGui::Unindent(static_cast<float>(row.depth) * ImGui::GetStyle().IndentSpacing + 1);
    ImGui::PopID();
}

void Hierarchy::click(Workspace& workspace, ObjectId object, size_t position) {
    const ImGuiIO& io = ImGui::GetIO();
    const auto anchor = std::ranges::find(rows_, anchor_, &Row::object);
    if (io.KeyShift && anchor != rows_.end()) {
        const auto other = static_cast<size_t>(anchor - rows_.begin());
        std::vector<ObjectId> range;
        for (size_t i = std::min(other, position); i <= std::max(other, position); ++i)
            if (rows_[i].object != object) range.push_back(rows_[i].object);
        range.push_back(object);
        workspace.later([&workspace, range] { workspace.select(range); });
        return;
    }
    anchor_ = object;
    if (io.KeyCtrl) workspace.later([&workspace, object] { workspace.toggle(object); });
    else workspace.later([&workspace, object] { workspace.select({object}); });
}

// Nas bordas da linha, solta antes ou depois dela; no meio, dentro dela.
void Hierarchy::acceptDrop(Workspace& workspace, const Row& row, Vec3 insertPoint) {
    const ImVec2 low = ImGui::GetItemRectMin();
    const ImVec2 high = ImGui::GetItemRectMax();
    if (!ImGui::BeginDragDropTarget()) return;
    const ObjectId object = row.object;
    if (const ImGuiPayload* file = ImGui::AcceptDragDropPayload(kFilePayload))
        useFile(workspace, static_cast<const char*>(file->Data), object, insertPoint);

    constexpr ImGuiDragDropFlags kPeek = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kObjectPayload, kPeek)) {
        const float where = (ImGui::GetMousePos().y - low.y) / (high.y - low.y);
        const bool above = where < 0.25f;
        const bool below = where > 0.75f && !open_.contains(object);
        ImDrawList& drawing = *ImGui::GetWindowDrawList();
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_DragDropTarget);
        if (above || below) drawing.AddLine({low.x, above ? low.y : high.y}, {high.x, above ? low.y : high.y}, color, 2);
        else drawing.AddRect(low, high, color, 0, 2);
        if (payload->IsDelivery()) {
            workspace.later([&workspace, object, above, below] {
                SceneDocument& scene = workspace.document;
                if (!above && !below) return scene.move(workspace.selection(), object);
                const ObjectId parent = scene.parent(object);
                const auto& siblings = scene.children(parent);
                const auto self = std::ranges::find(siblings, object);
                const ObjectId before = above ? object : std::next(self) == siblings.end() ? 0 : *std::next(self);
                scene.move(workspace.selection(), parent, before);
            });
            open_.insert(object);
        }
    }
    ImGui::EndDragDropTarget();
}

} // namespace eng
