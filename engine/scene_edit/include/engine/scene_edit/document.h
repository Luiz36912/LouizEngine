#pragma once
#include <engine/scene/scene.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eng {

// Número de um objeto no editor. Diferente de Entity, continua o mesmo depois de
// apagar e desfazer. 0 é a raiz da cena, que não é um objeto.
using ObjectId = uint32_t;
inline constexpr ObjectId kSceneRoot = 0;

// Uma cena aberta para edição, com desfazer e refazer. Cada função de edição vira um
// passo; ajustes seguidos e iguais (arrastar um valor) viram um só até endGesture().
class SceneDocument {
public:
    // Lança std::runtime_error se a cena for inválida.
    SceneDocument(Registry registry, std::string_view json, ObjectLibrary objects = {});

    std::string save() const; // texto do arquivo
    void markSaved() { savedStep_ = step_; }
    bool modified() const { return savedStep_ != step_; }

    // ---- consulta. Altere só pelas funções de edição: o resto não pode ser desfeito.
    const Registry& registry() const { return registry_; }
    World& world() { return world_; }
    const World& world() const { return world_; }
    const SceneSettings& settings() const { return settings_; }
    bool exists(ObjectId object) const { return nodes_.contains(object); }
    Entity entity(ObjectId object) const; // inválida para a raiz ou objeto apagado
    ObjectId object(Entity entity) const; // 0 se não for da cena
    ObjectId parent(ObjectId object) const { return nodes_.at(object).parent; }
    const std::vector<ObjectId>& children(ObjectId object) const { return nodes_.at(object).children; }
    bool contains(ObjectId ancestor, ObjectId object) const; // também se forem o mesmo
    std::string name(ObjectId object) const; // de Name, ou uma descrição
    const ObjectLibrary& objects() const { return objects_; }
    // Nome do original, se o objeto for uma cópia; senão, vazio. O que vem de dentro do original não aparece em
    // children(), e object() leva à cópia.
    const std::string& original(ObjectId object) const { return nodes_.at(object).original; }
    // O componente está diferente do original? false se não for uma cópia.
    bool differs(ObjectId object, const ComponentType& type) const;
    size_t objectCount() const { return nodes_.size() - 1; }
    // Sem os que já estão dentro de outro da lista.
    std::vector<ObjectId> topmost(std::span<const ObjectId> objects) const;

    // ---- edição
    ObjectId create(ObjectId parent, const Json& description); // como em um arquivo de cena
    std::vector<ObjectId> duplicate(std::span<const ObjectId> objects);
    void erase(std::span<const ObjectId> objects);
    // Muda de pai sem sair do lugar. before = irmão que fica logo depois; 0 = no fim.
    // Lança std::logic_error se o pai estiver dentro de um dos objetos ou for uma cópia.
    void move(std::span<const ObjectId> objects, ObjectId parent, ObjectId before = 0);

    // Valor do componente em cada objeto; vazio remove. Lança std::runtime_error se for inválido.
    void setComponent(std::span<const ObjectId> objects, const ComponentType& type, const std::optional<Json>& value);
    // Muda só um campo, mantendo os outros de cada objeto. Ignora quem não tem o componente.
    void setField(std::span<const ObjectId> objects, const ComponentType& type, const std::string& field,
                  const Json& value);
    void setField(std::span<const std::pair<ObjectId, Json>> values, const ComponentType& type, const std::string& field);
    void setTransforms(std::span<const std::pair<ObjectId, Transform>> transforms); // relativos ao pai
    void setNetworked(std::span<const ObjectId> objects, bool networked);
    void setSettings(const SceneSettings& settings);
    // Volta o componente ao que está no original. Ignora quem não é uma cópia.
    void revert(std::span<const ObjectId> objects, const ComponentType& type);

    // ---- objetos reutilizáveis
    std::string originalText(ObjectId object) const; // arquivo de um original igual a ele, na posição 0
    // Troca o objeto por uma cópia de um original com este texto, que entra em objects(). Lança
    // std::runtime_error se for inválido.
    void link(ObjectId object, const std::string& name, const std::string& text);
    void unlink(std::span<const ObjectId> objects); // as cópias viram objetos comuns
    void endGesture() { gesture_ = false; }
    // Uma mudança já feita fora da cena, como em um terreno, que entra no mesmo histórico. change(true) refaz.
    void record(std::string label, std::function<void(bool forward)> change);

    // ---- histórico
    const std::string* undoLabel() const; // nullptr se não houver o que desfazer
    const std::string* redoLabel() const;
    void undo();
    void redo();

private:
    struct Node {
        Entity entity;
        ObjectId parent = 0;
        std::vector<ObjectId> children; // na ordem do arquivo
        std::string original;       // de que objeto reutilizável é uma cópia
        std::vector<Entity> inside; // o que veio de dentro do original
    };
    struct Place {
        ObjectId parent = 0;
        size_t index = 0;
    };
    // Troca de um valor por outro. Vazio = não existe.
    struct ValueChange {
        enum class Kind { Component, Networked, Settings, Move } kind{};
        ObjectId object = 0;
        size_t type = 0; // em registry().types()
        std::optional<Json> before, after;
        Place from, to;
    };
    // Objeto com todos os descendentes, criado ou apagado.
    struct TreeChange {
        bool created = false;
        Place place;
        Json description;
        std::vector<ObjectId> ids; // em profundidade, na ordem de description
    };
    struct Change {
        std::optional<ValueChange> value;
        std::optional<TreeChange> tree;
        std::function<void(bool forward)> outside;
    };
    struct Edit {
        std::string label;
        std::vector<Change> changes;
        uint64_t before = 0; // passo da cena antes e depois
        uint64_t after = 0;
    };

    // Um original, com todos os campos, para comparar.
    struct Original {
        bool networked = false;
        std::vector<std::optional<Json>> values; // na ordem de registry().types()
    };

    const Original& valuesOf(const std::string& original) const;
    Json describeSelf(const Node& node) const;
    void replaceTree(ObjectId object, const Json& description, std::vector<Change>& changes);
    void requireOpen(ObjectId parent) const; // lança se for uma cópia
    Json describe(ObjectId object, std::vector<ObjectId>* ids) const;
    TreeChange plant(const Json& description, Place place);
    void insertTree(const Json& description, Place place, std::vector<ObjectId>& ids, size_t& next);
    void removeTree(ObjectId object);
    Place placeOf(ObjectId object) const;
    void relocate(ObjectId object, Place to);

    void apply(const ValueChange& change, bool forward);
    void apply(const Change& change, bool forward);
    void perform(std::string label, std::vector<ValueChange> changes, bool mergeable);
    void record(std::string label, std::vector<Change> changes);
    size_t typeIndex(const ComponentType& type) const;

    Registry registry_;
    ObjectLibrary objects_;
    mutable std::map<std::string, Original> originals_; // já lidos
    World world_;
    SceneSettings settings_;
    std::unordered_map<ObjectId, Node> nodes_;
    std::unordered_map<uint32_t, ObjectId> ids_; // por Entity::index
    ObjectId nextId_ = 1;

    std::vector<Edit> history_;
    size_t position_ = 0; // edições em vigor
    bool gesture_ = false; // a última edição ainda aceita continuação
    uint64_t step_ = 0;
    uint64_t lastStep_ = 0;
    uint64_t savedStep_ = 0;
};

} // namespace eng
