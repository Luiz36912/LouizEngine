#include <engine/core/string_id.h>

#include <deque>
#include <mutex>
#include <unordered_map>

namespace eng {
namespace {

struct Table {
    std::mutex mutex;
    std::deque<std::string> texts{std::string()}; // deque: referências não mudam ao crescer
    std::unordered_map<std::string_view, uint32_t> ids{{texts.front(), 0}};
};

Table& table() {
    static Table instance;
    return instance;
}

} // namespace

StringId::StringId(std::string_view text) {
    Table& t = table();
    const std::scoped_lock lock(t.mutex);
    if (const auto found = t.ids.find(text); found != t.ids.end()) {
        value_ = found->second;
        return;
    }
    value_ = static_cast<uint32_t>(t.texts.size());
    t.ids.emplace(t.texts.emplace_back(text), value_);
}

const std::string& StringId::text() const {
    Table& t = table();
    const std::scoped_lock lock(t.mutex);
    return t.texts[value_];
}

} // namespace eng
