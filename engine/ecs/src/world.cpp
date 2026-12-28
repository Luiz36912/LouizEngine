#include <engine/ecs/world.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <stdexcept>

namespace eng {

uint32_t detail::nextComponentIndex() {
    static std::atomic<uint32_t> next{0};
    return next.fetch_add(1);
}

Entity World::create() {
    checkNotIterating();
    if (free_.empty()) {
        generations_.push_back(0);
        return {static_cast<uint32_t>(generations_.size() - 1), 0};
    }
    const uint32_t index = free_.back();
    free_.pop_back();
    return {index, generations_[index]};
}

void World::destroy(Entity entity) {
    checkNotIterating();
    if (!alive(entity)) return;
    for (const auto& pool : pools_)
        if (pool) pool->remove(entity.index);
    ++generations_[entity.index];
    free_.push_back(entity.index);
}

void World::sortFree() { std::ranges::sort(free_, std::greater{}); }

std::vector<Entity> World::absorb(World&& other) {
    checkNotIterating();
    std::vector<Entity> places(other.generations_.size());
    other.eachEntity([&](Entity entity) { places[entity.index] = create(); });
    for (const auto& pool : other.pools_)
        if (pool) pool->moveInto(*this, places);
    other = World();
    return places;
}

void World::checkNotIterating() const {
    if (iterating_ > 0) throw std::logic_error("o mundo não pode mudar de estrutura dentro de each()");
}

void World::checkStructure(Entity entity) const {
    checkNotIterating();
    if (!alive(entity)) throw std::logic_error("entidade não existe mais");
}

} // namespace eng
