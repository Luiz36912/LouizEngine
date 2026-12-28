#pragma once
#include "field_editor.h"
#include "workspace.h"

#include <engine/scene_renderer/scene_renderer.h>

namespace eng {

// Dentro de uma janela do ImGui:
void drawInspector(Workspace& workspace, FieldEditor& editor, SceneRenderer& renderer); // componentes da seleção
void drawEnvironment(Workspace& workspace, FieldEditor& editor); // SceneSettings

} // namespace eng
