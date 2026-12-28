#include <session/game.h>
#include <session/trust.h>

#include <engine/core/file.h>
#include <engine/core/json.h>
#include <engine/core/log.h>

#include <format>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace eng {
namespace {

namespace fs = std::filesystem;

Json readKnown(const fs::path& file) {
    if (file.empty() || !fs::exists(file)) return Json::object();
    try {
        Json known = Json::parse(readTextFile(file));
        if (known.type() == Json::Type::Object) return known;
    } catch (const std::runtime_error&) {
    }
    log::warn("{} está danificado: os servidores conhecidos foram esquecidos", toUtf8(file));
    return Json::object();
}

void writeKnown(const fs::path& file, const Json& known) {
    fs::create_directories(file.parent_path());
    writeTextFile(file, known.dump());
}

} // namespace

crypto::KeyPair loadKey(const fs::path& file) {
    if (fs::exists(file)) {
        std::string text = readTextFile(file);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        if (const auto secret = crypto::keyFromHex(text)) return crypto::keyPairFrom(*secret);
        fs::path old = file;
        old += ".old";
        fs::rename(file, old);
        log::warn("{} não tem uma chave válida: criada outra; a anterior ficou em {}", toUtf8(file), toUtf8(old));
    }
    const crypto::KeyPair pair = crypto::makeKeyPair();
    fs::create_directories(file.parent_path());
    writeTextFile(file, ""); // fecha o acesso antes de haver algo a esconder
    std::error_code ignored; // nem todo disco tem permissões
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, ignored);
    writeTextFile(file, crypto::toHex(pair.secret));
    return pair;
}

ServerPlace KnownServers::find(const std::string& text) const {
    ServerPlace place;
    const size_t mark = text.find('#');
    place.name = text.substr(0, mark);
    place.address = net::resolve(place.name, kGamePort);
    if (place.name.find(':') == std::string::npos) place.name += std::format(":{}", place.address.port);
    if (mark != std::string::npos) {
        place.expected = text.substr(mark + 1);
        place.pinned = true;
        if (!crypto::validFingerprint(place.expected))
            throw std::runtime_error("o código do servidor, depois de #, precisa ter 32 letras e números");
    } else if (!net::isLocalNetwork(place.address.ip)) {
        const Json known = readKnown(file_);
        if (const Json* fingerprint = known.find(place.name); fingerprint && fingerprint->type() == Json::Type::String)
            place.expected = fingerprint->string();
    }
    return place;
}

void KnownServers::remember(const ServerPlace& place, const std::string& fingerprint) const {
    if (file_.empty() || net::isLocalNetwork(place.address.ip) || place.expected == fingerprint) return;
    Json known = readKnown(file_);
    known.set(place.name, fingerprint);
    writeKnown(file_, known);
}

void KnownServers::forget(const ServerPlace& place) const {
    if (file_.empty()) return;
    const Json known = readKnown(file_);
    Json rest = Json::object();
    for (const std::string& name : known.keys())
        if (name != place.name) rest.set(name, known.at(name));
    writeKnown(file_, rest);
}

} // namespace eng
