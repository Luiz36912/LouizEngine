#pragma once
#include "asset_list.h"

#include <engine/assets/rig.h>
#include <engine/scene/fields.h>

#include <imgui.h>

#include <optional>
#include <string>
#include <string_view>

namespace eng {

// Nome amigável de um componente; o próprio nome se não houver outro.
const char* componentLabel(const std::string& name);

// Linha "nome | valor" para um campo de qualquer componente, conforme o tipo. Um tipo de
// componente novo funciona sem mudar nada aqui; as dicas do .cpp só melhoram a aparência.
class FieldEditor {
public:
    explicit FieldEditor(const AssetList& assets) : assets_(assets) {}

    // data aponta para o componente. Devolve o novo valor quando a pessoa o muda. Chame
    // dentro de uma tabela de duas colunas.
    std::optional<Json> edit(const std::string& owner, const fields::Field& field, const void* data);

    // Modelo de onde saem os nomes de animações e de partes; nullptr = nenhum. Vale até a próxima chamada.
    void setRig(const Rig* rig) { rig_ = rig; }

private:
    std::optional<Json> editText(const std::string& current, bool multiline);
    std::optional<Json> editChoice(const std::string& current, std::string_view choices);
    std::optional<Json> editRotation(Quat current);

    const AssetList& assets_;
    const Rig* rig_ = nullptr;
    ImGuiID typing_ = 0; // texto em edição, que só vale ao terminar
    std::string typed_;
    ImGuiID turning_ = 0; // ângulos digitados: convertidos de volta, poderiam mudar sozinhos
    Quat turned_;
    Vec3 angles_;
};

} // namespace eng
