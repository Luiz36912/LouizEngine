#pragma once
#include <session/server_session.h>

#include <engine/core/fixed_step.h>
#include <engine/network/discovery.h>
#include <engine/network/loopback.h>
#include <engine/network/udp_socket.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace eng {

struct HostConfig {
    size_t maxPlayers = 16;
    size_t maxPerAddress = 8; // por endereço de internet
    std::string password; // vazia = entra quem quiser
    std::string scene;    // onde a partida começa, em scenes/; vazia = a de game.json
    bool online = false; // abre a porta para outros computadores
    net::Address address{net::kAnyIp, kGamePort};
    uint16_t discoveryPort = kDiscoveryPort; // 0 = não aparece na busca da rede local
    // Progresso, identidade do servidor (server.key) e banidos (banned.txt); vazia = nada fica guardado.
    std::filesystem::path saves;
};

// Uma partida hospedada neste processo, no servidor dedicado ou dentro do jogo.
class Host {
public:
    Host(const Game& game, const HostConfig& config);
    ~Host() { session_.close(); }
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // Entrada do jogador local, sem passar pela rede. Uma vez, antes de update().
    // Conecte em net::LoopbackIo::kPeer; vale enquanto o Host existir.
    net::PacketIo& connectLocal();

    void update(net::Seconds now); // executa os passos devidos e relê scripts e telas alterados
    ServerSession& session() { return session_; }
    const std::string& fingerprint() const { return fingerprint_; } // o código deste servidor
    uint16_t port() const { return socket_ ? socket_->port() : 0; }

private:
    Host(const Game& game, const HostConfig& config, const ServerOptions& options);
    void readBanned();

    std::filesystem::path bannedFile_;
    std::optional<std::filesystem::file_time_type> bannedTime_;
    std::string fingerprint_;
    std::unique_ptr<net::LoopbackIo> localServer_;
    std::unique_ptr<net::LoopbackIo> localClient_;
    std::optional<net::UdpSocket> socket_;
    std::optional<net::DiscoveryResponder> discovery_;
    ServerSession session_;
    FixedStep clock_{kTickRate};
    std::optional<net::Seconds> last_;
    net::Seconds scriptsChecked_ = 0;
};

} // namespace eng
