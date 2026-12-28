#pragma once
#include "workspace.h"

#include <string>
#include <unordered_set>
#include <vector>

namespace eng {

// Painel com a lista de objetos da cena. Arrastar muda a ordem ou o grupo.
class Hierarchy {
public:
    void draw(Workspace& workspace, Vec3 insertPoint); // dentro de uma janela do ImGui
    void reveal(const Workspace& workspace, ObjectId object); // abre os grupos e rola até ele

private:
    struct Row {
        ObjectId object = 0;
        int depth = 0;
    };

    void collect(const SceneDocument& scene, ObjectId parent, int depth);
    void drawRow(Workspace& workspace, const Row& row, size_t position, Vec3 insertPoint);
    void click(Workspace& workspace, ObjectId object, size_t position);
    void acceptDrop(Workspace& workspace, const Row& row, Vec3 insertPoint);

    std::string filter_;
    std::unordered_set<ObjectId> open_;
    std::vector<Row> rows_; // visíveis neste quadro
    ObjectId anchor_ = 0;   // início da seleção com Shift
    ObjectId reveal_ = 0;
};

} // namespace eng
