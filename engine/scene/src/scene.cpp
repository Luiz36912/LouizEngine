#include <engine/scene/scene.h>

#include <engine/core/bytes.h>
#include <engine/scene/hierarchy.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eng {
namespace {

constexpr uint32_t kFormatVersion = 1;

void loadEntities(const Registry& registry, const ObjectLibrary& objects, const Json& list, Entity parent,
                  const std::string& path, Scene& scene) {
    uint32_t position = 0;
    for (const Json& item : list.items()) {
        const std::string where = std::format("{}[{}]", path, position++);
        Entity entity;
        Json expanded;
        const bool copy = item.find("object") != nullptr;
        const Json& source = copy ? expanded : item;
        try {
            if (copy) expanded = objects.expand(item);
            entity = loadEntity(registry, source, scene.world);
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("{}: {}", where, error.what()));
        }
        if (scene.world.alive(parent)) setParent(scene.world, entity, parent);
        if (Networked* networked = scene.world.find<Networked>(entity)) networked->id = ++scene.networkedCount;
        if (const Json* children = source.find("children"))
            loadEntities(registry, objects, *children, entity, where + ".children", scene);
    }
}

void fill(const Registry& registry, const Json& root, const ObjectLibrary& objects, Scene& scene) {
    scene.settings = {};
    scene.networkedCount = 0;
    const Json& entities = sceneEntities(root);
    if (const Json* settings = root.find("settings")) fields::load(*settings, scene.settings);
    loadEntities(registry, objects, entities, {}, "entities", scene);
}

} // namespace

Json changes(const Json& value, const Json& base) {
    Json result = Json::object();
    for (const std::string& key : value.keys())
        if (const Json& field = value.at(key); !(field == base.at(key))) result.set(key, field);
    return result;
}

const Json& sceneEntities(const Json& scene) {
    if (const uint32_t version = scene.at("version").unsignedInteger(); version != kFormatVersion)
        throw std::runtime_error(std::format("versão de cena {} não suportada", version));
    return scene.at("entities");
}

Entity loadEntity(const Registry& registry, const Json& source, World& world) {
    const Entity entity = world.create();
    try {
        for (const std::string& key : source.keys())
            if (key != "components" && key != "children" && key != "networked")
                throw std::runtime_error(std::format("campo desconhecido \"{}\"", key));
        if (const Json* networked = source.find("networked"); networked && networked->boolean())
            world.add<Networked>(entity);
        if (const Json* components = source.find("components")) {
            for (const std::string& name : components->keys()) {
                const ComponentType* type = registry.find(name);
                if (!type) throw std::runtime_error(std::format("componente desconhecido \"{}\"", name));
                try {
                    type->loadJson(world, entity, components->at(name));
                } catch (const std::runtime_error& error) {
                    throw std::runtime_error(std::format("{}.{}", name, error.what()));
                }
            }
        }
    } catch (...) {
        world.destroy(entity);
        throw;
    }
    return entity;
}

Entity loadTree(const Registry& registry, const Json& source, World& world) {
    const Entity root = loadEntity(registry, source, world);
    const Json* children = source.find("children");
    if (!children) return root;
    try {
        for (const Json& child : children->items()) setParent(world, loadTree(registry, child, world), root);
    } catch (...) {
        destroyTree(world, root);
        throw;
    }
    return root;
}

Json saveEntity(const Registry& registry, const World& world, Entity entity) {
    Json item = Json::object();
    if (world.has<Networked>(entity)) item.set("networked", true);
    Json components = Json::object();
    for (const ComponentType& type : registry.types())
        if (type.has(world, entity)) components.set(type.name, changes(type.saveJson(world, entity), type.defaults));
    item.set("components", std::move(components));
    return item;
}

Json saveTree(const Registry& registry, World& world, Entity root) {
    const std::vector<Entity> tree = treeOf(world, root); // cada pai antes dos filhos
    std::unordered_map<uint32_t, Json> children;          // pelo índice do pai, do último ao primeiro
    Json result;
    for (size_t i = tree.size(); i-- > 0;) {
        Json item = saveEntity(registry, world, tree[i]);
        if (const auto own = children.find(tree[i].index); own != children.end()) {
            Json ordered = Json::array();
            const auto& items = own->second.items();
            for (size_t k = items.size(); k-- > 0;) ordered.push(items[k]);
            item.set("children", std::move(ordered));
        }
        if (i == 0) result = std::move(item);
        else children.try_emplace(world.get<Parent>(tree[i]).entity.index, Json::array()).first->second.push(std::move(item));
    }
    return result;
}

std::string sceneText(Json entities, const SceneSettings& settings) {
    Json root = Json::object();
    root.set("version", kFormatVersion);
    root.set("settings", changes(fields::save(settings), fields::save(SceneSettings{})));
    root.set("entities", std::move(entities));
    return root.dump();
}

Scene loadScene(const Registry& registry, std::string_view json, const ObjectLibrary& objects) {
    Scene scene;
    fill(registry, Json::parse(json), objects, scene);
    return scene;
}

void replaceScene(const Registry& registry, std::string_view json, const ObjectLibrary& objects, Scene& scene,
                  std::span<const Entity> keep, const std::function<void(const Scene&)>& check) {
    const Json root = Json::parse(json);
    Scene trial; // um erro aparece antes de destruir a atual
    fill(registry, root, objects, trial);
    if (check) check(trial);

    std::vector<Entity> doomed;
    scene.world.eachEntity([&](Entity entity) {
        if (std::ranges::find(keep, entity) == keep.end()) doomed.push_back(entity);
    });
    for (const Entity entity : doomed) scene.world.destroy(entity);
    scene.world.sortFree(); // a ordem do arquivo vale para quem procura entidades
    fill(registry, root, objects, scene);
}

Scene loadPart(const Registry& registry, std::string_view json, const ObjectLibrary& objects, const Transform& place, uint32_t firstId) {
    Scene part = loadScene(registry, json, objects);
    part.world.each<Networked>([&](Entity, Networked& networked) { networked.id += firstId - 1; });
    part.world.each<Transform>([&](Entity entity, Transform& transform) {
        if (!part.world.has<Parent>(entity)) transform = combine(place, transform);
    });
    return part;
}

std::vector<Entity> adopt(World& world, World&& part) {
    world.sortFree();
    std::vector<Entity> entities = world.absorb(std::move(part));
    for (const Entity entity : entities)
        if (Parent* parent = world.find<Parent>(entity)) parent->entity = entities[parent->entity.index];
    return entities;
}

uint64_t sceneHash(std::string_view json) {
    std::string normalized(json);
    std::erase(normalized, '\r');
    return hashText(normalized);
}

std::string saveScene(const Registry& registry, const World& world, const SceneSettings& settings) {
    std::vector<Entity> roots;
    std::unordered_map<uint32_t, std::vector<Entity>> children; // pelo índice do pai
    world.eachEntity([&](Entity entity) {
        const Parent* parent = world.find<Parent>(entity);
        if (parent && world.alive(parent->entity)) children[parent->entity.index].push_back(entity);
        else roots.push_back(entity);
    });

    const auto save = [&](const auto& self, const std::vector<Entity>& entities) -> Json {
        Json list = Json::array();
        for (const Entity entity : entities) {
            Json item = saveEntity(registry, world, entity);
            if (const auto found = children.find(entity.index); found != children.end())
                item.set("children", self(self, found->second));
            list.push(std::move(item));
        }
        return list;
    };

    return sceneText(save(save, roots), settings);
}

} // namespace eng
