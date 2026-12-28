#include <engine/scene_edit/document.h>

#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <stdexcept>

namespace eng {
namespace {
constexpr size_t kMaxHistory = 500;
}

SceneDocument::SceneDocument(Registry registry, std::string_view json, ObjectLibrary objects)
    : registry_(std::move(registry)), objects_(std::move(objects)) {
    settings_ = loadScene(registry_, json, objects_).settings; // indica o lugar de um erro
    nodes_[kSceneRoot] = {};
    size_t index = 0;
    const Json root = Json::parse(json);
    for (const Json& entity : sceneEntities(root).items()) {
        std::vector<ObjectId> ids;
        size_t next = 0;
        insertTree(entity, {kSceneRoot, index++}, ids, next);
    }
}

std::string SceneDocument::save() const {
    Json entities = Json::array();
    for (const ObjectId object : children(kSceneRoot)) entities.push(describe(object, nullptr));
    return sceneText(std::move(entities), settings_);
}

// ---- consulta

Entity SceneDocument::entity(ObjectId object) const {
    const auto found = nodes_.find(object);
    return found == nodes_.end() ? Entity{} : found->second.entity;
}

ObjectId SceneDocument::object(Entity entity) const {
    if (!world_.alive(entity)) return kSceneRoot;
    const auto found = ids_.find(entity.index);
    return found == ids_.end() ? kSceneRoot : found->second;
}

bool SceneDocument::contains(ObjectId ancestor, ObjectId object) const {
    while (object != ancestor && object != kSceneRoot) object = parent(object);
    return object == ancestor;
}

std::string SceneDocument::name(ObjectId object) const {
    if (object == kSceneRoot) return "Cena";
    const Entity self = entity(object);
    if (const Name* name = world_.find<Name>(self); name && !name->value.empty()) return name->value.text();
    if (const Model* model = world_.find<Model>(self)) return model->asset == StringId("cube") ? "Bloco" : model->asset.text();
    for (const ComponentType& type : registry_.types())
        if (type.name != "Transform" && type.has(world_, self)) return type.name;
    return children(object).empty() ? "Vazio" : "Grupo";
}

bool SceneDocument::differs(ObjectId object, const ComponentType& type) const {
    const Node& node = nodes_.at(object);
    if (node.original.empty()) return false;
    const std::optional<Json>& value = valuesOf(node.original).values[typeIndex(type)];
    if (!type.has(world_, node.entity)) return value.has_value();
    return !value || !(type.saveJson(world_, node.entity) == *value);
}

std::vector<ObjectId> SceneDocument::topmost(std::span<const ObjectId> objects) const {
    std::vector<ObjectId> result;
    for (const ObjectId object : objects) {
        if (object == kSceneRoot || !exists(object) || std::ranges::find(result, object) != result.end()) continue;
        bool inside = false;
        for (ObjectId above = parent(object); above != kSceneRoot && !inside; above = parent(above))
            inside = std::ranges::find(objects, above) != objects.end();
        if (!inside) result.push_back(object);
    }
    return result;
}

// ---- árvore

const SceneDocument::Original& SceneDocument::valuesOf(const std::string& original) const {
    const auto found = originals_.find(original);
    if (found != originals_.end()) return found->second;
    World scratch;
    const Entity entity = loadEntity(registry_, objects_.original(original), scratch);
    Original result{scratch.has<Networked>(entity), {}};
    for (const ComponentType& type : registry_.types())
        result.values.push_back(type.has(scratch, entity) ? std::optional(type.saveJson(scratch, entity)) : std::nullopt);
    return originals_[original] = std::move(result);
}

// Sem os filhos. De uma cópia, só o que ela tem de diferente.
Json SceneDocument::describeSelf(const Node& node) const {
    if (node.original.empty()) return saveEntity(registry_, world_, node.entity);
    const Original& original = valuesOf(node.original);
    Json item = Json::object();
    item.set("object", node.original);
    if (const bool networked = world_.has<Networked>(node.entity); networked != original.networked) item.set("networked", networked);
    Json components = Json::object();
    for (size_t i = 0; i < original.values.size(); ++i) {
        const ComponentType& type = registry_.types()[i];
        const std::optional<Json>& base = original.values[i];
        if (!type.has(world_, node.entity)) {
            if (base) components.set(type.name, Json());
            continue;
        }
        Json different = changes(type.saveJson(world_, node.entity), base ? *base : type.defaults);
        if (!base || !different.keys().empty()) components.set(type.name, std::move(different));
    }
    if (!components.keys().empty()) item.set("components", std::move(components));
    return item;
}

Json SceneDocument::describe(ObjectId object, std::vector<ObjectId>* ids) const {
    const Node& node = nodes_.at(object);
    if (ids) ids->push_back(object);
    Json item = describeSelf(node);
    if (!node.children.empty()) {
        Json list = Json::array();
        for (const ObjectId child : node.children) list.push(describe(child, ids));
        item.set("children", std::move(list));
    }
    return item;
}

SceneDocument::Place SceneDocument::placeOf(ObjectId object) const {
    const ObjectId above = parent(object);
    const auto& siblings = children(above);
    return {above, static_cast<size_t>(std::ranges::find(siblings, object) - siblings.begin())};
}

// ids[next...] são reaproveitados; o que faltar é numerado agora.
void SceneDocument::insertTree(const Json& description, Place place, std::vector<ObjectId>& ids, size_t& next) {
    const Json* original = description.find("object");
    const Entity entity = original ? loadTree(registry_, objects_.expand(description), world_)
                                   : loadEntity(registry_, description, world_);
    if (next == ids.size()) ids.push_back(nextId_++);
    const ObjectId id = ids[next++];
    if (place.parent != kSceneRoot) setParent(world_, entity, this->entity(place.parent));
    Node& node = nodes_[id] = {entity, place.parent, {}, {}, {}};
    ids_[entity.index] = id;
    if (original) {
        node.original = original->string();
        node.inside = treeOf(world_, entity);
        node.inside.erase(node.inside.begin());
        for (const Entity part : node.inside) ids_[part.index] = id;
    }
    auto& siblings = nodes_.at(place.parent).children;
    siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(std::min(place.index, siblings.size())), id);
    if (const Json* list = description.find("children")) {
        size_t index = 0;
        for (const Json& child : list->items()) insertTree(child, {id, index++}, ids, next);
    }
}

void SceneDocument::removeTree(ObjectId object) {
    std::erase(nodes_.at(parent(object)).children, object);
    std::vector<ObjectId> doomed{object};
    for (size_t i = 0; i < doomed.size(); ++i) {
        const auto node = nodes_.extract(doomed[i]);
        doomed.insert(doomed.end(), node.mapped().children.begin(), node.mapped().children.end());
        std::vector<Entity> entities = node.mapped().inside;
        entities.push_back(node.mapped().entity);
        for (const Entity entity : entities) {
            ids_.erase(entity.index);
            world_.destroy(entity);
        }
    }
}

void SceneDocument::relocate(ObjectId object, Place to) {
    Node& node = nodes_.at(object);
    std::erase(nodes_.at(node.parent).children, object);
    auto& siblings = nodes_.at(to.parent).children;
    siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(std::min(to.index, siblings.size())), object);
    node.parent = to.parent;
    setParent(world_, node.entity, to.parent == kSceneRoot ? Entity{} : entity(to.parent));
}

// ---- mudanças

void SceneDocument::apply(const ValueChange& change, bool forward) {
    const std::optional<Json>& value = forward ? change.after : change.before;
    switch (change.kind) {
    case ValueChange::Kind::Component: {
        const ComponentType& type = registry_.types()[change.type];
        if (value) type.loadJson(world_, entity(change.object), *value);
        else type.remove(world_, entity(change.object));
        break;
    }
    case ValueChange::Kind::Networked:
        if (value) world_.add<Networked>(entity(change.object));
        else world_.remove<Networked>(entity(change.object));
        break;
    case ValueChange::Kind::Settings: {
        SceneSettings settings;
        fields::load(*value, settings);
        settings_ = settings;
        break;
    }
    case ValueChange::Kind::Move: relocate(change.object, forward ? change.to : change.from); break;
    }
}

void SceneDocument::apply(const Change& change, bool forward) {
    if (change.value) return apply(*change.value, forward);
    if (change.outside) return change.outside(forward);
    const TreeChange& tree = *change.tree;
    if (tree.created != forward) return removeTree(tree.ids.front());
    std::vector<ObjectId> ids = tree.ids;
    size_t next = 0;
    insertTree(tree.description, tree.place, ids, next);
}

void SceneDocument::record(std::string label, std::vector<Change> changes) {
    history_.resize(position_);
    if (history_.size() == kMaxHistory) history_.erase(history_.begin());
    history_.push_back({std::move(label), std::move(changes), step_, ++lastStep_});
    step_ = lastStep_;
    position_ = history_.size();
    gesture_ = false;
}

void SceneDocument::record(std::string label, std::function<void(bool forward)> change) {
    std::vector<Change> changes(1);
    changes.front().outside = std::move(change);
    record(std::move(label), std::move(changes));
}

// Aplica e registra. Se uma mudança for recusada, desfaz as anteriores.
void SceneDocument::perform(std::string label, std::vector<ValueChange> changes, bool mergeable) {
    if (std::ranges::all_of(changes, [](const ValueChange& change) { return change.before == change.after; })) return;
    size_t done = 0;
    try {
        for (; done < changes.size(); ++done) apply(changes[done], true);
    } catch (...) {
        while (done > 0) apply(changes[--done], false);
        throw;
    }

    // Continuação do mesmo ajuste: só troca o valor final.
    if (mergeable && gesture_ && position_ == history_.size() && history_[position_ - 1].label == label) {
        Edit& last = history_[position_ - 1];
        const bool same = std::ranges::equal(last.changes, changes, [](const Change& a, const ValueChange& b) {
            return a.value && a.value->kind == b.kind && a.value->object == b.object && a.value->type == b.type;
        });
        if (same) {
            for (size_t i = 0; i < changes.size(); ++i) last.changes[i].value->after = std::move(changes[i].after);
            step_ = last.after = ++lastStep_;
            return;
        }
    }
    std::vector<Change> list;
    for (ValueChange& change : changes) list.push_back({std::move(change), {}, {}});
    record(std::move(label), std::move(list));
    gesture_ = mergeable;
}

size_t SceneDocument::typeIndex(const ComponentType& type) const { return registry_.indexOf(type.name); }

SceneDocument::TreeChange SceneDocument::plant(const Json& description, Place place) {
    TreeChange tree{true, place, description, {}};
    size_t next = 0;
    try {
        insertTree(description, place, tree.ids, next);
    } catch (...) { // um filho inválido: não deixa a parte já criada
        if (!tree.ids.empty()) removeTree(tree.ids.front());
        throw;
    }
    return tree;
}

void SceneDocument::requireOpen(ObjectId parent) const {
    if (!original(parent).empty())
        throw std::logic_error("\"" + name(parent) + "\" é uma cópia: para pôr algo dentro, abra o original ou separe a cópia dele");
}

ObjectId SceneDocument::create(ObjectId parent, const Json& description) {
    requireOpen(parent);
    TreeChange tree = plant(description, {parent, children(parent).size()});
    const ObjectId id = tree.ids.front();
    std::vector<Change> changes;
    changes.push_back({{}, std::move(tree)});
    record("Criar " + name(id), std::move(changes));
    return id;
}

std::vector<ObjectId> SceneDocument::duplicate(std::span<const ObjectId> objects) {
    std::vector<ObjectId> copies;
    std::vector<Change> changes;
    for (const ObjectId object : topmost(objects)) {
        const Place place = placeOf(object);
        TreeChange tree = plant(describe(object, nullptr), {place.parent, place.index + 1});
        copies.push_back(tree.ids.front());
        changes.push_back({{}, std::move(tree)});
    }
    if (!changes.empty()) record("Duplicar", std::move(changes));
    return copies;
}

void SceneDocument::erase(std::span<const ObjectId> objects) {
    std::vector<Change> changes;
    for (const ObjectId object : topmost(objects)) {
        TreeChange tree;
        tree.place = placeOf(object);
        tree.description = describe(object, &tree.ids);
        removeTree(object);
        changes.push_back({{}, std::move(tree)});
    }
    if (!changes.empty()) record("Apagar", std::move(changes));
}

void SceneDocument::move(std::span<const ObjectId> objects, ObjectId parent, ObjectId before) {
    const std::vector<ObjectId> moved = topmost(objects);
    requireOpen(parent);
    for (const ObjectId object : moved)
        if (contains(object, parent)) throw std::logic_error("um objeto não pode ficar dentro de si mesmo");
    while (before != 0 && std::ranges::find(moved, before) != moved.end()) { // o próximo que não vai sair dali
        const Place place = placeOf(before);
        before = place.index + 1 < children(place.parent).size() ? children(place.parent)[place.index + 1] : 0;
    }

    const size_t transform = registry_.indexOf("Transform");
    const Transform base = parent == kSceneRoot ? Transform{} : worldTransform(world_, entity(parent));
    std::vector<Change> changes;
    for (const ObjectId object : moved) {
        const Entity self = entity(object);
        const Place from = placeOf(object);
        std::vector<ObjectId> siblings = children(parent); // posições contadas já sem o objeto, como em relocate()
        std::erase(siblings, object);
        const auto position = before == 0 ? siblings.end() : std::ranges::find(siblings, before);
        const Place to{parent, static_cast<size_t>(position - siblings.begin())};
        if (from.parent == to.parent && from.index == to.index) continue;
        if (from.parent != parent && world_.has<Transform>(self)) {
            ValueChange place;
            place.kind = ValueChange::Kind::Component;
            place.object = object;
            place.type = transform;
            place.before = fields::save(world_.get<Transform>(self));
            place.after = fields::save(relativeTo(base, worldTransform(world_, self)));
            apply(place, true);
            changes.push_back({std::move(place), {}});
        }
        ValueChange change;
        change.kind = ValueChange::Kind::Move;
        change.object = object;
        change.from = from;
        change.to = to;
        apply(change, true);
        changes.push_back({std::move(change), {}});
    }
    if (!changes.empty()) record("Mover na lista", std::move(changes));
}

void SceneDocument::setComponent(std::span<const ObjectId> objects, const ComponentType& type,
                                 const std::optional<Json>& value) {
    std::vector<ValueChange> changes;
    for (const ObjectId object : objects) {
        const Entity self = entity(object);
        if (!world_.alive(self)) continue;
        ValueChange change;
        change.kind = ValueChange::Kind::Component;
        change.object = object;
        change.type = typeIndex(type);
        if (type.has(world_, self)) change.before = type.saveJson(world_, self);
        change.after = value;
        changes.push_back(std::move(change));
    }
    perform(value ? "Alterar " + type.name : "Remover " + type.name, std::move(changes), false);
}

void SceneDocument::setField(std::span<const ObjectId> objects, const ComponentType& type, const std::string& field,
                             const Json& value) {
    std::vector<std::pair<ObjectId, Json>> values;
    for (const ObjectId object : objects) values.emplace_back(object, value);
    setField(values, type, field);
}

void SceneDocument::setField(std::span<const std::pair<ObjectId, Json>> values, const ComponentType& type,
                             const std::string& field) {
    std::vector<ValueChange> changes;
    for (const auto& [object, value] : values) {
        const Entity self = entity(object);
        if (!type.has(world_, self)) continue;
        ValueChange change;
        change.kind = ValueChange::Kind::Component;
        change.object = object;
        change.type = typeIndex(type);
        change.before = type.saveJson(world_, self);
        change.after = change.before;
        change.after->set(field, value);
        changes.push_back(std::move(change));
    }
    perform("Alterar " + type.name + "." + field, std::move(changes), true);
}

void SceneDocument::revert(std::span<const ObjectId> objects, const ComponentType& type) {
    std::vector<ValueChange> changes;
    for (const ObjectId object : objects) {
        if (!exists(object) || !differs(object, type)) continue;
        ValueChange change;
        change.kind = ValueChange::Kind::Component;
        change.object = object;
        change.type = typeIndex(type);
        if (type.has(world_, entity(object))) change.before = type.saveJson(world_, entity(object));
        change.after = valuesOf(original(object)).values[change.type];
        changes.push_back(std::move(change));
    }
    perform("Voltar " + type.name + " ao original", std::move(changes), false);
}

// ---- objetos reutilizáveis

std::string SceneDocument::originalText(ObjectId object) const {
    Json item = describe(object, nullptr);
    Json components = item.find("components") ? item.at("components") : Json::object();
    if (const Json* transform = components.find("Transform"); transform && transform->isObject()) {
        Json centered = *transform;
        if (centered.find("position")) centered.set("position", fields::toJson(Vec3{}));
        components.set("Transform", std::move(centered));
        item.set("components", std::move(components));
    }
    Json entities = Json::array();
    entities.push(std::move(item));
    return sceneText(std::move(entities), {});
}

// O número do objeto continua o mesmo.
void SceneDocument::replaceTree(ObjectId object, const Json& description, std::vector<Change>& changes) {
    TreeChange before;
    before.place = placeOf(object);
    before.description = describe(object, &before.ids);
    TreeChange after{true, before.place, description, {object}};
    removeTree(object);
    size_t next = 0;
    insertTree(description, after.place, after.ids, next);
    changes.push_back({{}, std::move(before)});
    changes.push_back({{}, std::move(after)});
}

void SceneDocument::link(ObjectId object, const std::string& name, const std::string& text) {
    objects_.set(name, text);
    originals_.clear();
    Json copy = Json::object();
    copy.set("object", name);
    if (const Transform* transform = world_.find<Transform>(entity(object))) {
        Json place = Json::object();
        place.set("position", fields::toJson(transform->position));
        Json components = Json::object();
        components.set("Transform", std::move(place));
        copy.set("components", std::move(components));
    }
    std::vector<Change> changes;
    replaceTree(object, copy, changes);
    record("Tornar reutilizável", std::move(changes));
}

void SceneDocument::unlink(std::span<const ObjectId> objects) {
    std::vector<Change> changes;
    for (const ObjectId object : objects)
        if (exists(object) && !original(object).empty())
            replaceTree(object, objects_.expand(describe(object, nullptr)), changes);
    if (!changes.empty()) record("Separar do original", std::move(changes));
}

void SceneDocument::setTransforms(std::span<const std::pair<ObjectId, Transform>> transforms) {
    const size_t type = registry_.indexOf("Transform");
    std::vector<ValueChange> changes;
    for (const auto& [object, transform] : transforms) {
        const Transform* current = world_.find<Transform>(entity(object));
        if (!current) continue;
        ValueChange change;
        change.kind = ValueChange::Kind::Component;
        change.object = object;
        change.type = type;
        change.before = fields::save(*current);
        change.after = fields::save(transform);
        changes.push_back(std::move(change));
    }
    perform("Mover objeto", std::move(changes), true);
}

void SceneDocument::setNetworked(std::span<const ObjectId> objects, bool networked) {
    std::vector<ValueChange> changes;
    for (const ObjectId object : objects) {
        const Entity self = entity(object);
        if (!world_.alive(self)) continue;
        ValueChange change;
        change.kind = ValueChange::Kind::Networked;
        change.object = object;
        if (world_.has<Networked>(self)) change.before = Json(true);
        if (networked) change.after = Json(true);
        changes.push_back(std::move(change));
    }
    perform("Alterar rede", std::move(changes), false);
}

void SceneDocument::setSettings(const SceneSettings& settings) {
    ValueChange change;
    change.kind = ValueChange::Kind::Settings;
    change.before = fields::save(settings_);
    change.after = fields::save(settings);
    std::vector<ValueChange> changes;
    changes.push_back(std::move(change));
    perform("Alterar ambiente", std::move(changes), true);
}

// ---- histórico

const std::string* SceneDocument::undoLabel() const { return position_ > 0 ? &history_[position_ - 1].label : nullptr; }
const std::string* SceneDocument::redoLabel() const {
    return position_ < history_.size() ? &history_[position_].label : nullptr;
}

void SceneDocument::undo() {
    if (position_ == 0) return;
    const Edit& edit = history_[--position_];
    for (auto change = edit.changes.rbegin(); change != edit.changes.rend(); ++change) apply(*change, false);
    step_ = edit.before;
    gesture_ = false;
}

void SceneDocument::redo() {
    if (position_ == history_.size()) return;
    const Edit& edit = history_[position_++];
    for (const Change& change : edit.changes) apply(change, true);
    step_ = edit.after;
    gesture_ = false;
}

} // namespace eng
