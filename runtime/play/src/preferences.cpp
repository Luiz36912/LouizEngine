#include <play/preferences.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>
#include <system_error>

namespace eng {
namespace {

struct Flag {
    std::string_view name;
    bool Preferences::*field;
};
constexpr std::array kFlags{Flag{"subtitles", &Preferences::subtitles}, Flag{"fullscreen", &Preferences::fullscreen},
                            Flag{"vsync", &Preferences::vsync}, Flag{"invertLook", &Preferences::invertLook}};

struct Percent {
    std::string_view name;
    int Preferences::*field;
    int least, most, step;
};
constexpr std::array kPercents{Percent{"volume", &Preferences::volume, 0, 100, 5},          Percent{"music", &Preferences::music, 0, 100, 5},
                               Percent{"effects", &Preferences::effects, 0, 100, 5},        Percent{"voices", &Preferences::voices, 0, 100, 5},
                               Percent{"brightness", &Preferences::brightness, 50, 150, 5}, Percent{"mouse", &Preferences::mouse, 20, 300, 10}};

// Acabamento: cada qualidade já traz o seu, e a pessoa pode trocar um a um.
struct Finish {
    std::string_view name;
    std::optional<bool> Preferences::*field;
    bool (*shown)(const GraphicsOptions&);
};
constexpr std::array kFinishes{
    Finish{"smoothEdges", &Preferences::smoothEdges, [](const GraphicsOptions& options) { return options.smoothEdges; }},
    Finish{"ambientOcclusion", &Preferences::ambientOcclusion, [](const GraphicsOptions& options) { return options.ambientOcclusion; }},
    Finish{"bloom", &Preferences::bloom, [](const GraphicsOptions& options) { return options.bloom; }},
    Finish{"indirectLight", &Preferences::indirectLight, [](const GraphicsOptions& options) { return options.indirectLight; }},
    Finish{"reflections", &Preferences::reflections, [](const GraphicsOptions& options) { return options.reflections > 0; }}};

constexpr std::array<std::string_view, 4> kQualities{"auto", "low", "medium", "high"};
constexpr std::array kWindows{Extent2D{1280, 720},  Extent2D{1366, 768},  Extent2D{1600, 900}, Extent2D{1920, 1080},
                              Extent2D{2560, 1440}, Extent2D{3200, 1800}, Extent2D{3840, 2160}};

template <class T, size_t N>
const T* find(const std::array<T, N>& list, std::string_view name) {
    const auto found = std::ranges::find(list, name, &T::name);
    return found == list.end() ? nullptr : &*found;
}

std::optional<int> number(std::string_view text) {
    double value = 0; // um controle deslizante manda "70.0"
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !(std::abs(value) < 1e6)) return std::nullopt;
    return static_cast<int>(std::lround(value));
}

std::optional<Extent2D> extent(std::string_view text) {
    const size_t cross = text.find('x');
    if (cross == std::string_view::npos) return std::nullopt;
    const auto width = number(text.substr(0, cross)), height = number(text.substr(cross + 1));
    constexpr int kLeast = 320, kMost = 16384;
    if (!width || !height || *width < kLeast || *height < kLeast / 2 || *width > kMost || *height > kMost) return std::nullopt;
    return Extent2D{static_cast<uint32_t>(*width), static_cast<uint32_t>(*height)};
}

Quality qualityOf(const Preferences& preferences, Quality suggested) {
    return preferences.quality == "low" ? Quality::Low : preferences.quality == "medium" ? Quality::Medium
         : preferences.quality == "high" ? Quality::High : suggested;
}

void setQuality(Preferences& preferences, std::string_view quality) {
    preferences.quality = quality;
    for (const Finish& finish : kFinishes) preferences.*finish.field = std::nullopt;
}

// Só as que cabem; sem nenhuma, a menor.
std::vector<Extent2D> windowsFor(Extent2D room) {
    std::vector<Extent2D> result;
    for (const Extent2D size : kWindows)
        if (result.empty() || (size.width <= room.width && size.height <= room.height)) result.push_back(size);
    return result;
}

} // namespace

const std::vector<std::string_view>& preferenceNames() {
    static const std::vector<std::string_view> names = [] {
        std::vector<std::string_view> all{"quality", "window"};
        for (const Flag& flag : kFlags) all.push_back(flag.name);
        for (const Percent& percent : kPercents) all.push_back(percent.name);
        for (const Finish& finish : kFinishes) all.push_back(finish.name);
        return all;
    }();
    return names;
}

Json preferenceValue(const Preferences& preferences, std::string_view name, const Computer& computer) {
    if (const Flag* flag = find(kFlags, name)) return preferences.*flag->field;
    if (const Percent* percent = find(kPercents, name)) return static_cast<double>(preferences.*percent->field);
    if (const Finish* finish = find(kFinishes, name)) return finish->shown(graphicsOptions(preferences, computer.suggested));
    if (name == "quality") return preferences.quality;
    if (name == "window") return std::format("{} x {}", computer.window.width, computer.window.height);
    return {};
}

bool setPreference(Preferences& preferences, std::string_view name, std::string_view value) {
    const auto truth = value == "true" ? std::optional(true) : value == "false" ? std::optional(false) : std::nullopt;
    if (const Flag* flag = find(kFlags, name)) {
        if (truth) preferences.*flag->field = *truth;
        return truth.has_value();
    }
    if (const Finish* finish = find(kFinishes, name)) {
        if (truth) preferences.*finish->field = truth;
        return truth.has_value();
    }
    if (const Percent* percent = find(kPercents, name)) {
        const auto wanted = number(value);
        if (wanted) preferences.*percent->field = std::clamp(*wanted, percent->least, percent->most);
        return wanted.has_value();
    }
    if (name == "quality") {
        if (std::ranges::find(kQualities, value) == kQualities.end()) return false;
        setQuality(preferences, value);
        return true;
    }
    if (name == "window") {
        const auto wanted = extent(value);
        if (wanted) preferences.window = *wanted;
        return wanted.has_value();
    }
    return false;
}

bool stepPreference(Preferences& preferences, std::string_view name, int way, const Computer& computer) {
    if (const Flag* flag = find(kFlags, name)) {
        preferences.*flag->field = !(preferences.*flag->field);
        return true;
    }
    if (const Finish* finish = find(kFinishes, name)) {
        preferences.*finish->field = !finish->shown(graphicsOptions(preferences, computer.suggested));
        return true;
    }
    if (const Percent* percent = find(kPercents, name)) {
        preferences.*percent->field = std::clamp(preferences.*percent->field + way * percent->step, percent->least, percent->most);
        return true;
    }
    if (name == "quality") {
        const auto count = static_cast<int>(kQualities.size());
        const auto now = static_cast<int>(std::ranges::find(kQualities, preferences.quality) - kQualities.begin());
        setQuality(preferences, kQualities[static_cast<size_t>(((now + way) % count + count) % count)]);
        return true;
    }
    if (name == "window") { // a partir do tamanho que ela tem agora, que a pessoa pode ter mudado puxando a borda
        const std::vector<Extent2D> sizes = windowsFor(computer.room);
        const uint32_t now = computer.window.width;
        if (way > 0) {
            const auto next = std::ranges::find_if(sizes, [&](Extent2D size) { return size.width > now; });
            preferences.window = next == sizes.end() ? sizes.front() : *next;
        } else {
            const auto next = std::find_if(sizes.rbegin(), sizes.rend(), [&](Extent2D size) { return size.width < now; });
            preferences.window = next == sizes.rend() ? sizes.back() : *next;
        }
        return true;
    }
    return false;
}

GraphicsOptions graphicsOptions(const Preferences& preferences, Quality suggested) {
    GraphicsOptions result = graphicsOptions(qualityOf(preferences, suggested));
    result.smoothEdges = preferences.smoothEdges.value_or(result.smoothEdges);
    result.ambientOcclusion = preferences.ambientOcclusion.value_or(result.ambientOcclusion);
    result.bloom = preferences.bloom.value_or(result.bloom);
    result.indirectLight = preferences.indirectLight.value_or(result.indirectLight);
    if (preferences.reflections) result.reflections = *preferences.reflections ? std::max(result.reflections, 256u) : 0;
    result.brightness = static_cast<float>(preferences.brightness) / 100;
    return result;
}

Preferences loadPreferences(const std::filesystem::path& file) {
    if (file.empty() || !std::filesystem::exists(file)) return {};
    try {
        const Json json = Json::parse(readTextFile(file));
        Preferences read;
        const auto apply = [&](std::string_view name) {
            const Json* found = json.find(std::string(name));
            if (!found) return; // de uma versão anterior
            const std::string value = found->type() == Json::Type::Bool     ? (found->boolean() ? "true" : "false")
                                      : found->type() == Json::Type::Number ? std::format("{}", found->number())
                                                                            : found->string();
            if (!setPreference(read, name, value)) throw std::runtime_error(std::format("{}: \"{}\" não serve", name, value));
        };
        apply("quality"); // antes do acabamento, que ela desfaz
        for (const std::string_view name : preferenceNames())
            if (name != "quality") apply(name);
        if (const Json* language = json.find("language")) read.language = language->string();
        return read;
    } catch (const std::runtime_error& error) {
        log::warn("{}: {}", toUtf8(file), error.what());
        return {};
    }
}

void savePreferences(const std::filesystem::path& file, const Preferences& preferences) {
    if (file.empty()) return;
    Json json = Json::object();
    json.set("language", preferences.language);
    json.set("quality", preferences.quality);
    if (!preferences.window.empty()) json.set("window", std::format("{}x{}", preferences.window.width, preferences.window.height));
    for (const Flag& flag : kFlags) json.set(std::string(flag.name), preferences.*flag.field);
    for (const Percent& percent : kPercents) json.set(std::string(percent.name), static_cast<double>(preferences.*percent.field));
    for (const Finish& finish : kFinishes)
        if (const auto& chosen = preferences.*finish.field) json.set(std::string(finish.name), *chosen);
    try {
        writeTextFile(file, json.dump());
    } catch (const std::runtime_error& error) {
        log::warn("{}", error.what());
    }
}

} // namespace eng
