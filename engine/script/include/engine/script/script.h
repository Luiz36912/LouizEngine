#pragma once
#include <engine/core/json.h>
#include <engine/core/string_id.h>
#include <engine/scene/registry.h>

namespace eng {

// Comportamento de uma entidade, em Luau. Só o servidor executa.
struct Script {
    static constexpr bool kServerOnly = true;

    StringId asset; // arquivo da pasta scripts, como "door.luau"
    Json values;    // objeto que o script lê em "values"

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("values", values);
    }
};

inline void registerScriptComponents(Registry& registry) { registry.add<Script>("Script"); }

} // namespace eng
