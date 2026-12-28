#include <session/host.h>
#include <session/trust.h>

#include <engine/core/file.h>
#include <engine/core/log.h>

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <utility>

namespace eng {

namespace {

ServerOptions sessionOptions(const HostConfig& config) {
    ServerOptions options{.maxPlayers = config.maxPlayers, .maxPerAddress = config.maxPerAddress, .saves = config.saves, .scene = config.scene, .online = config.online};
    if (!config.online) return options;
    options.password = config.password;
    if (!config.saves.empty()) options.identity = loadKey(config.saves / "server.key");
    return options;
}

} // namespace

Host::Host(const Game& game, const HostConfig& config) : Host(game, config, sessionOptions(config)) {}

Host::Host(const Game& game, const HostConfig& config, const ServerOptions& options)
    : fingerprint_(crypto::fingerprint(options.identity.shared)), session_(game, options) {
    if (!config.online) return;
    if (!config.saves.empty()) bannedFile_ = config.saves / "banned.txt";
    readBanned();
    socket_.emplace(config.address);
    session_.listen(*socket_);
    log::info("Partida aberta em {}", net::Address{config.address.ip, socket_->port()}.text());
    log::info("Código deste servidor: {} (quem entra com endereço#código confere que é ele mesmo)", fingerprint_);
    if (config.discoveryPort == 0) return;
    try {
        discovery_.emplace(net::Address{config.address.ip, config.discoveryPort}, discoveryHash(game),
                           game.name, socket_->port());
    } catch (const std::runtime_error& error) {
        log::warn("A partida não aparecerá na busca da rede local: {}", error.what());
    }
}

net::PacketIo& Host::connectLocal() {
    if (localServer_) throw std::logic_error("jogador local já conectado");
    std::tie(localServer_, localClient_) = net::LoopbackIo::createPair();
    session_.listen(*localServer_);
    return *localClient_;
}

void Host::update(net::Seconds now) {
    const double elapsed = last_ ? std::max(now - *last_, 0.0) : 0.0;
    last_ = now;
    const uint32_t steps = clock_.advance(
        std::chrono::duration_cast<FixedStep::Duration>(std::chrono::duration<double>(elapsed)));
    if (now - scriptsChecked_ >= 1) {
        scriptsChecked_ = now;
        readBanned();
        if (session_.reloadFiles()) log::info("Scripts e telas recarregados");
    }
    for (uint32_t i = 0; i < steps; ++i) session_.step(now);
    if (discovery_) discovery_->update(session_.playerCount());
}

// Um código de jogador ou endereço por linha; o que vem depois de # é comentário. Vale na hora.
void Host::readBanned() {
    if (bannedFile_.empty()) return;
    std::error_code error;
    const auto time = std::filesystem::last_write_time(bannedFile_, error);
    const auto found = error ? std::nullopt : std::optional(time);
    if (found == bannedTime_) return;
    bannedTime_ = found;
    std::set<std::string> banned;
    try {
        std::istringstream lines(found ? readTextFile(bannedFile_) : std::string());
        for (std::string line; std::getline(lines, line);)
            if (std::string entry; std::istringstream(line.substr(0, line.find('#'))) >> entry) banned.insert(entry);
    } catch (const std::runtime_error& problem) { // em uso por um editor de texto, por exemplo
        log::warn("Lista de banidos não lida: {}", problem.what());
        bannedTime_.reset();
        return;
    }
    if (found) log::info("Banidos: {}", banned.size());
    session_.setBanned(std::move(banned));
}

} // namespace eng
