#include <engine/gui/state.h>

#include <cstddef>

namespace eng {

bool GuiState::shown(const GuiScreen& screen) const {
    const auto found = screens.find(screen.name);
    return found == screens.end() ? screen.open : found->second;
}

void GuiState::apply(const Json& changes) {
    const Json& newValues = changes.at("values");
    for (const std::string& name : newValues.keys()) {
        const Json& value = newValues.at(name);
        if (value.type() == Json::Type::Null) values.erase(name);
        else values.insert_or_assign(name, value);
    }
    const Json& newScreens = changes.at("screens");
    for (const std::string& name : newScreens.keys()) {
        const Json& value = newScreens.at(name);
        if (value.type() == Json::Type::Null) screens.erase(name);
        else screens.insert_or_assign(name, value.boolean());
    }
}

const Json* GuiScope::find(std::string_view name) const {
    const size_t dot = name.find('.');
    const std::string_view first = name.substr(0, dot);
    const Json* found = nullptr;
    for (const GuiScope* scope = this; scope && !found; scope = scope->outer) {
        if (scope->item) {
            if (first == "index") found = &scope->index;
            else if (first == "item") found = scope->item;
            else if (scope->item->isObject()) found = scope->item->find(first);
        } else if (scope->state) {
            const auto& values = first.starts_with('@') ? scope->state->local : scope->state->values;
            if (const auto value = values.find(first); value != values.end()) found = &value->second;
        }
    }
    for (size_t at = dot; found && at != std::string_view::npos;) {
        const size_t start = at + 1;
        at = name.find('.', start);
        found = found->isObject() ? found->find(name.substr(start, at == std::string_view::npos ? at : at - start)) : nullptr;
    }
    return found;
}

} // namespace eng
