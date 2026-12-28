#include <engine/gui/store.h>

#include <engine/core/base64.h>

#include <format>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {
constexpr size_t kMaxName = 64;
constexpr size_t kMaxValues = 1000;
constexpr size_t kMaxValueSize = 16 * 1024; // em texto
} // namespace

const GuiScreen& GuiStore::screen(const std::string& name) const {
    if (const GuiScreen* found = library_.find(name)) return *found;
    throw std::runtime_error(std::format("não há a tela ui/{}.json", name));
}

GuiStore::Personal& GuiStore::personal(uint32_t player) {
    const auto found = players_.find(player);
    if (found == players_.end()) throw std::runtime_error("este jogador já saiu");
    return found->second;
}

void GuiStore::addPlayer(uint32_t player) {
    Personal& added = players_[player] = {};
    for (const auto& [name, value] : shared_.values) added.values.insert(name);
    for (const auto& [name, shown] : shared_.screens) added.screens.insert(name);
}

void GuiStore::removePlayer(uint32_t player) { players_.erase(player); }

void GuiStore::set(const std::string& name, Json value, Player player) {
    if (value.dump().size() > kMaxValueSize) throw std::runtime_error(std::format("o valor \"{}\" é grande demais", name));
    store(name, std::move(value), player);
}

void GuiStore::setData(const std::string& name, std::span<const std::byte> data, Player player) {
    if (data.size() > kMaxGuiData) throw std::runtime_error(std::format("o buffer \"{}\" tem {} bytes; o limite é {}", name, data.size(), kMaxGuiData));
    store(name, toBase64(data), player);
}

void GuiStore::store(const std::string& name, Json value, Player player) {
    if (name.empty() || name.size() > kMaxName) throw std::runtime_error("nome de valor vazio ou longo demais");
    GuiState& state = player ? personal(*player).state : shared_;
    const auto current = state.values.find(name);
    if (current == state.values.end() ? value.type() == Json::Type::Null : current->second == value) return;
    if (value.type() == Json::Type::Null) state.values.erase(current);
    else if (current != state.values.end()) current->second = std::move(value);
    else if (state.values.size() < kMaxValues) state.values.emplace(name, std::move(value));
    else throw std::runtime_error("valores demais na interface");
    if (player) personal(*player).values.insert(name);
    else
        for (auto& [id, person] : players_) person.values.insert(name);
}

void GuiStore::show(const std::string& name, bool shown, Player player) {
    screen(name);
    if (player) {
        personal(*player).state.screens.insert_or_assign(name, shown);
        personal(*player).screens.insert(name);
        return;
    }
    shared_.screens.insert_or_assign(name, shown); // vale para todos, mesmo para quem tinha escolha própria
    for (auto& [id, person] : players_) {
        person.state.screens.erase(name);
        person.screens.insert(name);
    }
}

bool GuiStore::shown(const std::string& name, Player player) const {
    const GuiScreen& asked = screen(name);
    if (const auto person = player ? players_.find(*player) : players_.end(); person != players_.end())
        if (const auto own = person->second.state.screens.find(name); own != person->second.state.screens.end())
            return own->second;
    return shared_.shown(asked);
}

Json GuiStore::takeChanges(uint32_t player) {
    Personal& person = personal(player);
    if (person.values.empty() && person.screens.empty()) return {};
    const auto collect = [](const auto& names, const auto& own, const auto& shared) {
        Json result = Json::object();
        for (const std::string& name : names) {
            if (const auto mine = own.find(name); mine != own.end()) result.set(name, mine->second);
            else if (const auto all = shared.find(name); all != shared.end()) result.set(name, all->second);
            else result.set(name, {});
        }
        return result;
    };
    Json changes = Json::object();
    changes.set("values", collect(std::exchange(person.values, {}), person.state.values, shared_.values));
    changes.set("screens", collect(std::exchange(person.screens, {}), person.state.screens, shared_.screens));
    return changes;
}

GuiState GuiStore::view(uint32_t player) const {
    const auto found = players_.find(player);
    if (found == players_.end()) return shared_;
    GuiState result = found->second.state;
    result.values.insert(shared_.values.begin(), shared_.values.end()); // não troca os que já existem
    result.screens.insert(shared_.screens.begin(), shared_.screens.end());
    return result;
}

} // namespace eng
