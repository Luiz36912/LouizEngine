#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace eng {

// Referência a um objeto do mundo. Continua segura depois que ele é destruído:
// a geração deixa de bater e alive() devolve false.
struct Entity {
    uint32_t index = UINT32_MAX;
    uint32_t generation = 0;
    bool operator==(const Entity&) const = default;
};

class World;

namespace detail {

inline constexpr uint32_t kAbsent = UINT32_MAX;

uint32_t nextComponentIndex();
template <class T>
uint32_t componentIndex() {
    static const uint32_t index = nextComponentIndex();
    return index;
}

class PoolBase {
public:
    virtual ~PoolBase() = default;
    virtual void remove(uint32_t entity) = 0;
    virtual void moveInto(World& target, std::span<const Entity> places) = 0; // places: por índice de agora

    uint32_t slot(uint32_t entity) const {
        const uint32_t page = entity / kPageSize;
        return page < pages_.size() && pages_[page] ? (*pages_[page])[entity % kPageSize] : kAbsent;
    }
    const std::vector<uint32_t>& entities() const { return entities_; }

protected:
    static constexpr uint32_t kPageSize = 4096;

    void setSlot(uint32_t entity, uint32_t slot) {
        const uint32_t page = entity / kPageSize;
        if (page >= pages_.size()) pages_.resize(page + 1);
        if (!pages_[page]) {
            pages_[page] = std::make_unique<std::array<uint32_t, kPageSize>>();
            pages_[page]->fill(kAbsent);
        }
        (*pages_[page])[entity % kPageSize] = slot;
    }

    std::vector<uint32_t> entities_; // entities_[i] é dona de values_[i]
    std::vector<std::unique_ptr<std::array<uint32_t, kPageSize>>> pages_;
};

// Componentes de um tipo, lado a lado na memória.
template <class T>
class Pool final : public PoolBase {
public:
    T& set(uint32_t entity, T value) {
        if (const uint32_t existing = slot(entity); existing != kAbsent) return values_[existing] = std::move(value);
        setSlot(entity, static_cast<uint32_t>(values_.size()));
        entities_.push_back(entity);
        return values_.emplace_back(std::move(value));
    }
    void remove(uint32_t entity) override {
        const uint32_t hole = slot(entity);
        if (hole == kAbsent) return;
        const uint32_t moved = entities_.back(); // o último ocupa o buraco
        if (moved != entity) {
            values_[hole] = std::move(values_.back());
            entities_[hole] = moved;
            setSlot(moved, hole);
        }
        setSlot(entity, kAbsent);
        values_.pop_back();
        entities_.pop_back();
    }
    void moveInto(World& target, std::span<const Entity> places) override;
    T* find(uint32_t entity) {
        const uint32_t index = slot(entity);
        return index == kAbsent ? nullptr : &values_[index];
    }

private:
    std::vector<T> values_;
};

} // namespace detail

// Entidades são só identificadores; os dados ficam em componentes (structs comuns)
// e o comportamento em funções que percorrem o mundo com each().
class World {
public:
    World() = default;
    World(World&&) = default;
    World& operator=(World&&) = default;

    Entity create();
    void destroy(Entity entity); // ignora entidade já destruída
    bool alive(Entity entity) const {
        return entity.index < generations_.size() && generations_[entity.index] == entity.generation;
    }
    // Depois de destruir muita coisa: os próximos create() usam os índices livres em ordem crescente, como em um
    // mundo novo.
    void sortFree();
    size_t size() const { return generations_.size() - free_.size(); }
    // Traz tudo o que há em other, que fica vazio. Devolve, por Entity::index de other, a nova referência de cada
    // entidade. As que estiverem guardadas dentro de componentes não mudam: cabe a quem chama corrigi-las.
    std::vector<Entity> absorb(World&& other);

    // Substitui o componente se já existir. A referência vale até a próxima
    // inclusão ou remoção de um componente do mesmo tipo.
    template <class T>
    T& add(Entity entity, T value = {}) {
        checkStructure(entity);
        return pool<T>().set(entity.index, std::move(value));
    }
    template <class T>
    void remove(Entity entity) {
        checkStructure(entity);
        if (auto* existing = findPool<T>()) existing->remove(entity.index);
    }

    template <class T>
    T* find(Entity entity) { // nullptr se não tiver o componente ou não existir mais
        auto* existing = findPool<T>();
        return existing && alive(entity) ? existing->find(entity.index) : nullptr;
    }
    template <class T>
    const T* find(Entity entity) const {
        return const_cast<World*>(this)->find<T>(entity);
    }
    template <class T>
    T& get(Entity entity) {
        if (T* value = find<T>(entity)) return *value;
        throw std::logic_error("entidade sem o componente pedido");
    }
    template <class T>
    bool has(Entity entity) const {
        return find<T>(entity) != nullptr;
    }

    // Chama f(entidade, componentes...) para quem tem todos os tipos, começando pelo
    // mais raro. Tipos só lidos podem ser const. Durante a chamada é proibido criar,
    // destruir, incluir ou remover (lança std::logic_error): guarde em uma lista e faça
    // depois.
    template <class... Ts, class F>
    void each(F&& f) {
        static_assert(sizeof...(Ts) > 0);
        const std::tuple<PoolOf<Ts>*...> pools{findPool<std::remove_const_t<Ts>>()...};
        if (!(std::get<PoolOf<Ts>*>(pools) && ...)) return;

        const std::vector<uint32_t>* smallest = nullptr;
        ((smallest = !smallest || std::get<PoolOf<Ts>*>(pools)->entities().size() < smallest->size()
                         ? &std::get<PoolOf<Ts>*>(pools)->entities()
                         : smallest),
         ...);

        const IterationGuard guard(iterating_);
        for (const uint32_t index : *smallest) {
            const std::tuple<Ts*...> values{std::get<PoolOf<Ts>*>(pools)->find(index)...};
            if ((std::get<Ts*>(values) && ...)) f(Entity{index, generations_[index]}, *std::get<Ts*>(values)...);
        }
    }

    // Todas as entidades vivas, em ordem de índice.
    template <class F>
    void eachEntity(F&& f) const {
        std::vector<bool> dead(generations_.size());
        for (const uint32_t index : free_) dead[index] = true;
        for (uint32_t index = 0; index < generations_.size(); ++index)
            if (!dead[index]) f(Entity{index, generations_[index]});
    }

private:
    template <class T>
    using PoolOf = detail::Pool<std::remove_const_t<T>>;

    struct IterationGuard {
        explicit IterationGuard(int& counter) : counter_(counter) { ++counter_; }
        ~IterationGuard() { --counter_; }
        IterationGuard(const IterationGuard&) = delete;
        IterationGuard& operator=(const IterationGuard&) = delete;
        int& counter_;
    };

    void checkNotIterating() const;
    void checkStructure(Entity entity) const; // viva e fora de each()

    template <class T>
    detail::Pool<T>* findPool() {
        const uint32_t index = detail::componentIndex<T>();
        return index < pools_.size() ? static_cast<detail::Pool<T>*>(pools_[index].get()) : nullptr;
    }
    template <class T>
    detail::Pool<T>& pool() {
        const uint32_t index = detail::componentIndex<T>();
        if (index >= pools_.size()) pools_.resize(index + 1);
        if (!pools_[index]) pools_[index] = std::make_unique<detail::Pool<T>>();
        return static_cast<detail::Pool<T>&>(*pools_[index]);
    }

    std::vector<uint32_t> generations_;
    std::vector<uint32_t> free_;
    std::vector<std::unique_ptr<detail::PoolBase>> pools_; // por componentIndex
    int iterating_ = 0;
};

template <class T>
void detail::Pool<T>::moveInto(World& target, std::span<const Entity> places) {
    for (size_t i = 0; i < entities_.size(); ++i) target.add<T>(places[entities_[i]], std::move(values_[i]));
}

} // namespace eng
