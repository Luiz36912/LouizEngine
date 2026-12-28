#include <engine/scene/objects.h>

#include <engine/core/bytes.h>
#include <engine/core/file.h>
#include <engine/scene/scene.h>

#include <format>
#include <optional>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

constexpr int kMaxDepth = 16; // originais dentro de originais

Json merged(const Json& original, const Json& changes) {
    Json result = original;
    for (const std::string& key : changes.keys()) result.set(key, changes.at(key));
    return result;
}

} // namespace

ObjectLibrary::ObjectLibrary(const std::filesystem::path& folder) {
    const auto attempt = [&](const std::string& name, const auto& action) {
        try {
            action();
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::format("objects/{}: {}", name, error.what()));
        }
    };
    for (const std::string& name : filesIn(folder, ".json"))
        attempt(name, [&] { originals_[name] = read(readTextFile(folder / fromUtf8(name))); });
    for (const auto& [name, original] : originals_) // só com todos lidos: um pode usar outro
        attempt(name, [&] { this->original(name); });
}

ObjectLibrary::Original ObjectLibrary::read(std::string_view text) {
    const Json entities = sceneEntities(Json::parse(text));
    if (entities.items().size() != 1)
        throw std::runtime_error("um objeto reutilizável tem uma única entidade na raiz; as outras ficam em \"children\" dela");
    return {entities.at(size_t{0}), sceneHash(text)};
}

void ObjectLibrary::set(const std::string& name, std::string_view text) {
    Original next = read(text);
    std::optional<Original> before;
    if (const auto found = originals_.find(name); found != originals_.end()) before = found->second;
    originals_[name] = std::move(next);
    try {
        for (const auto& [other, original] : originals_) this->original(other); // quem o usa também continua válido
    } catch (...) {
        if (before) originals_[name] = std::move(*before);
        else originals_.erase(name);
        throw;
    }
}

std::vector<std::string> ObjectLibrary::names() const {
    std::vector<std::string> result;
    for (const auto& [name, original] : originals_) result.push_back(name);
    return result;
}

uint64_t ObjectLibrary::hash() const {
    uint64_t result = originals_.size();
    for (const auto& [name, original] : originals_) result = hashText(name, result * 31 + original.hash);
    return result;
}

Json ObjectLibrary::original(const std::string& name) const {
    Json copy = Json::object();
    copy.set("object", name);
    return expand(copy);
}

Json ObjectLibrary::expand(const Json& entity, int depth) const {
    if (depth > kMaxDepth) throw std::runtime_error("o objeto contém ele mesmo");
    const Json* object = entity.find("object");
    if (!object) {
        const Json* children = entity.find("children");
        if (!children) return entity;
        Json list = Json::array();
        for (const Json& child : children->items()) list.push(expand(child, depth));
        Json result = entity;
        result.set("children", std::move(list));
        return result;
    }

    const auto found = originals_.find(object->string());
    if (found == originals_.end()) throw std::runtime_error(std::format("não existe objects/{}", object->string()));
    for (const std::string& key : entity.keys())
        if (key != "object" && key != "networked" && key != "components")
            throw std::runtime_error(std::format("uma cópia de {} não pode ter \"{}\"", object->string(), key));
    Json result = expand(found->second.entity, depth + 1);
    if (const Json* networked = entity.find("networked")) result.set("networked", *networked);
    const Json* changes = entity.find("components");
    if (!changes) return result;

    const Json* own = result.find("components");
    const Json base = own ? *own : Json::object();
    Json components = Json::object();
    for (const std::string& name : base.keys()) {
        const Json* change = changes->find(name);
        if (!change) components.set(name, base.at(name));
        else if (change->type() != Json::Type::Null) components.set(name, merged(base.at(name), *change));
    }
    for (const std::string& name : changes->keys())
        if (!base.find(name) && changes->at(name).type() != Json::Type::Null) components.set(name, changes->at(name));
    result.set("components", std::move(components));
    return result;
}

} // namespace eng
