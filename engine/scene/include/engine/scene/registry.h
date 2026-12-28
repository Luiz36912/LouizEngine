#pragma once
#include <engine/ecs/world.h>
#include <engine/scene/fields.h>

#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Operações de um componente sem conhecer o tipo em tempo de compilação.
struct ComponentType {
    std::string name;
    uint64_t schema = 0;
    bool (*has)(const World&, Entity) = nullptr;
    void (*remove)(World&, Entity) = nullptr;
    Json (*saveJson)(const World&, Entity) = nullptr;
    Json defaults; // saveJson() de um componente recém-criado
    void (*loadJson)(World&, Entity, const Json&) = nullptr;
    void* (*data)(World&, Entity) = nullptr; // nullptr se a entidade não o tiver
    std::vector<fields::Field> fields;       // posições dentro de data()

    // Vazias se o componente só existir no servidor (T::kServerOnly).
    void (*saveBytes)(const World&, Entity, ByteWriter&) = nullptr;
    void (*loadBytes)(World&, Entity, ByteReader&) = nullptr;
};

// Componentes que aparecem em arquivos e na rede. Servidor e clientes precisam
// registrar os mesmos, na mesma ordem.
class Registry {
public:
    static constexpr size_t kMaxTypes = 47; // a rede usa uma máscara de 48 bits, um deles para o pai

    template <class T>
    void add(std::string name) {
        ComponentType type;
        type.schema = fields::schemaHash<T>(hashText(name));
        type.name = std::move(name);
        type.has = [](const World& world, Entity entity) { return world.has<T>(entity); };
        type.remove = [](World& world, Entity entity) { world.remove<T>(entity); };
        type.saveJson = [](const World& world, Entity entity) { return fields::save(*world.find<T>(entity)); };
        type.loadJson = [](World& world, Entity entity, const Json& json) {
            T value{};
            fields::load(json, value);
            world.add<T>(entity, std::move(value));
        };
        type.defaults = fields::save(T{});
        type.data = [](World& world, Entity entity) -> void* { return world.find<T>(entity); };
        type.fields = fields::describe<T>();
        if constexpr (!requires { T::kServerOnly; }) {
            type.saveBytes = [](const World& world, Entity entity, ByteWriter& out) {
                fields::save(out, *world.find<T>(entity));
            };
            type.loadBytes = [](World& world, Entity entity, ByteReader& in) {
                T value{};
                fields::load(in, value);
                if (!in.failed()) world.add<T>(entity, std::move(value));
            };
        }
        insert(std::move(type));
    }

    const std::vector<ComponentType>& types() const { return types_; }
    const ComponentType* find(std::string_view name) const;
    size_t indexOf(std::string_view name) const; // lança std::logic_error se faltar
    uint64_t schemaHash() const;                 // igual só entre programas compatíveis

private:
    void insert(ComponentType type);

    std::vector<ComponentType> types_;
};

// Os de components.h, menos Parent e Networked.
void registerSceneComponents(Registry& registry);

} // namespace eng
