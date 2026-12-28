#pragma once
#include "luau.h"

#include <engine/core/json.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>
#include <engine/scene/fields.h>

#include <cstddef>
#include <optional>
#include <string_view>

// Conversão entre valores do Luau e da engine. As funções que leem lançam
// std::runtime_error se o valor não servir.
namespace eng::script {

// Entidades e componentes viajam como um número de 64 bits: não ocupam memória do
// Luau, comparam por valor e servem de chave de tabela.
inline constexpr int kEntityTag = 1;
inline constexpr int kComponentTag = 2;

struct ComponentRef {
    Entity entity;
    size_t type = 0; // posição no Registry
};

void pushEntity(lua_State* L, Entity entity); // nil se for inválida
void pushComponent(lua_State* L, ComponentRef component);
void pushVector(lua_State* L, Vec3 value);
void pushJson(lua_State* L, const Json& value); // listas de 3 números viram vector; tabelas só para leitura
void pushField(lua_State* L, const fields::Field& field, const std::byte* component);

std::optional<Entity> toEntity(lua_State* L, int index);
std::optional<ComponentRef> toComponent(lua_State* L, int index);
float toFloat(lua_State* L, int index);
std::optional<std::string_view> toBytes(lua_State* L, int index); // de um buffer ou de um texto, que continua no Luau
Vec3 toVector(lua_State* L, int index);
StringId toText(lua_State* L, int index);
constexpr size_t kMaxText = 100; // uma entidade precisa caber em um pacote de rede
Json toJson(lua_State* L, int index, int depth = 0, size_t maxText = kMaxText);
// Para gravar em disco: tudo volta como era. Vetores e listas não se confundem, números usam a
// precisão inteira, os textos podem ser longos e as tabelas lidas podem ser mudadas.
Json toSaved(lua_State* L, int index, int depth = 0);
void pushSaved(lua_State* L, const Json& value);
void readField(lua_State* L, int index, const fields::Field& field, std::byte* component);

} // namespace eng::script
