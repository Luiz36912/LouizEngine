#include <engine/save/save_store.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace eng {
namespace {

namespace fs = std::filesystem;

constexpr double kInterval = 5; // segundos entre gravações
constexpr size_t kMaxSize = size_t{4} << 20; // aproximado, por arquivo
constexpr uint32_t kVersion = 1; // do formato do arquivo

fs::path withSuffix(fs::path file, const char* suffix) { return file += suffix; }

size_t sizeOf(const Json& value) {
    size_t size = 12;
    if (value.type() == Json::Type::String) size += value.string().size();
    if (value.isObject())
        for (const std::string& key : value.keys()) size += key.size() + 4;
    if (value.isObject() || value.isArray())
        for (const Json& item : value.items()) size += sizeOf(item);
    return size;
}

std::map<std::string, Json> read(const fs::path& file) {
    const Json json = Json::parse(readTextFile(file));
    if (json.at("version").unsignedInteger() != kVersion) throw std::runtime_error("gravado por outra versão da engine");
    const Json& data = json.at("data");
    std::map<std::string, Json> values;
    for (const std::string& name : data.keys()) values.emplace(name, data.at(name));
    return values;
}

// O arquivo ou, se faltar ou estiver danificado, a cópia anterior dele. Um arquivo danificado
// é guardado com outro nome. Lança se nem isso for possível.
std::map<std::string, Json> readOrRecover(const fs::path& file) {
    for (const fs::path& candidate : {file, withSuffix(file, ".bak")}) {
        if (!fs::exists(candidate)) continue;
        try {
            auto values = read(candidate);
            if (candidate != file) log::warn("Progresso recuperado da cópia anterior: {}", toUtf8(candidate));
            return values;
        } catch (const std::runtime_error& error) {
            const fs::path broken = withSuffix(candidate, ".broken");
            fs::rename(candidate, broken);
            log::error("Progresso danificado, guardado em {}: {}", toUtf8(broken), error.what());
        }
    }
    return {};
}

void write(const fs::path& file, const std::map<std::string, Json>& values) {
    Json data = Json::object();
    for (const auto& [name, value] : values) data.set(name, value);
    Json json = Json::object();
    json.set("version", kVersion);
    json.set("data", std::move(data));

    fs::create_directories(file.parent_path());
    const fs::path fresh = withSuffix(file, ".tmp");
    writeTextFile(fresh, json.dump());
    if (fs::exists(file)) fs::rename(file, withSuffix(file, ".bak"));
    fs::rename(fresh, file);
}

} // namespace

SaveStore::SaveStore(fs::path folder) : folder_(std::move(folder)) {
    open("", folder_.empty() ? fs::path() : folder_ / "world.json");
}

SaveStore::~SaveStore() {
    try {
        flush();
    } catch (const std::exception& error) {
        log::error("Progresso não gravado: {}", error.what());
    }
}

void SaveStore::open(const std::string& key, fs::path file) {
    const auto [found, fresh] = documents_.try_emplace(key);
    Document& document = found->second;
    document.open = true;
    if (!fresh || file.empty()) return; // ainda na memória: mais novo que o do disco
    try {
        document.values = readOrRecover(file);
        for (const auto& [name, value] : document.values) document.size += name.size() + sizeOf(value);
        document.file = std::move(file);
    } catch (const std::exception& error) { // sem file, o que está no disco fica como está
        log::error("Progresso ilegível, e por isso não será gravado nesta partida: {}", error.what());
    }
}

void SaveStore::addPlayer(uint32_t player, const std::string& key) {
    const auto simple = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; };
    if (!std::ranges::all_of(key, simple)) throw std::invalid_argument("identificação de jogador inválida");
    const std::string name = key.empty() ? std::format("?{}", player) : key;
    players_[player] = name;
    open(name, key.empty() || folder_.empty() ? fs::path() : folder_ / "players" / (key + ".json"));
}

void SaveStore::removePlayer(uint32_t player) {
    const auto found = players_.find(player);
    if (found == players_.end()) return;
    documents_.at(found->second).open = false;
    players_.erase(found);
    next_ = 0;
    forgetClosed();
}

void SaveStore::forgetClosed() {
    std::erase_if(documents_, [&](const auto& entry) {
        const auto& [key, document] = entry;
        if (document.open) return false;
        if (key.starts_with('?')) return true;
        return !document.file.empty() && document.written == document.version; // sem arquivo, só existe aqui
    });
}

SaveStore::Document& SaveStore::document(Player player) {
    return const_cast<Document&>(std::as_const(*this).document(player));
}
const SaveStore::Document& SaveStore::document(Player player) const {
    if (!player) return documents_.at("");
    const auto found = players_.find(*player);
    if (found == players_.end()) throw std::runtime_error("o jogador já saiu");
    return documents_.at(found->second);
}

const Json* SaveStore::find(const std::string& name, Player player) const {
    const auto& values = document(player).values;
    const auto found = values.find(name);
    return found == values.end() ? nullptr : &found->second;
}

void SaveStore::set(const std::string& name, Json value, Player player) {
    Document& target = document(player);
    const auto found = target.values.find(name);
    const size_t before = found == target.values.end() ? 0 : name.size() + sizeOf(found->second);
    if (value.type() == Json::Type::Null) {
        if (found == target.values.end()) return;
        target.values.erase(found);
        target.size -= before;
    } else {
        if (found != target.values.end() && found->second == value) return;
        const size_t size = target.size - before + name.size() + sizeOf(value);
        if (size > kMaxSize) throw std::runtime_error(std::format("progresso com mais de {} MB", kMaxSize >> 20));
        target.size = size;
        target.values.insert_or_assign(name, std::move(value));
    }
    ++target.version;
}

void SaveStore::clear(Player player) {
    Document& target = document(player);
    if (target.values.empty()) return;
    target.values.clear();
    target.size = 0;
    ++target.version;
}

void SaveStore::startWriting() {
    std::vector<Job> jobs;
    for (const auto& [key, document] : documents_)
        if (!document.file.empty() && document.written != document.version)
            jobs.push_back({key, document.file, document.version, document.values, {}});
    if (jobs.empty()) return;
    writing_ = std::async(std::launch::async, [jobs = std::move(jobs)]() mutable {
        for (Job& job : jobs) {
            try {
                write(job.file, job.values);
            } catch (const std::exception& error) {
                job.error = error.what();
            }
        }
        return std::move(jobs);
    });
}

void SaveStore::finishWriting() {
    if (!writing_.valid()) return;
    bool failed = false;
    for (const Job& job : writing_.get()) {
        if (job.error.empty()) {
            documents_.at(job.document).written = job.version; // só some daqui depois de gravado
            continue;
        }
        if (!failed && !failing_) log::error("Progresso não gravado; vou tentar de novo: {}", job.error);
        failed = true;
    }
    failing_ = failed;
    forgetClosed();
}

void SaveStore::update(double now) {
    if (writing_.valid()) {
        if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        finishWriting();
    }
    if (now < next_) return;
    next_ = now + kInterval;
    startWriting();
}

void SaveStore::flush() {
    finishWriting();
    startWriting();
    finishWriting();
}

} // namespace eng
