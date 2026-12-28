#pragma once
#include <engine/crypto/handshake.h>
#include <engine/network/connection.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace eng::net {

struct ClientConfig {
    uint64_t protocol = 0; // precisa ser igual ao do servidor
    crypto::KeyPair identity = crypto::makeKeyPair(); // quem este cliente é para o servidor
    crypto::Key password{}; // de crypto::passwordKey()
    std::string expectedServer; // crypto::fingerprint() do servidor; vazio aceita qualquer um
};

class Client {
public:
    enum class State { Connecting, Connected, Closed };
    enum class Problem { None, Other, Password, WrongServer };

    // Começa a conectar. io deve viver mais que o Client.
    Client(PacketIo& io, const Address& server, ClientConfig config, Seconds now);
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    std::vector<Message> receive(Seconds now);
    void flush(Seconds now);
    void close(); // avisa o servidor

    State state() const { return state_; }
    const std::string& closeReason() const { return closeReason_; }
    Problem problem() const { return problem_; }
    // Só depois de Connected; lança std::logic_error.
    Connection& connection();
    const crypto::Key& serverKey() const { return handshake_.peer(); } // idem; já provada

private:
    void handleReply(std::span<const std::byte> message, Seconds now);
    void closeWith(std::string reason, Problem problem = Problem::Other);

    PacketIo& io_;
    Address server_;
    ClientConfig config_;
    uint64_t id_;
    crypto::Handshake handshake_;
    std::vector<std::byte> hello_; // 1ª mensagem do aperto de mão
    std::vector<std::byte> next_;  // pacote do aperto de mão a repetir até haver resposta
    Seconds started_;
    std::optional<Seconds> challenged_; // quando chegou o último Challenge
    Seconds lastHandshake_ = -1e9;
    State state_ = State::Connecting;
    std::string closeReason_;
    Problem problem_ = Problem::None;
    std::optional<Connection> connection_; // existe desde o Reply; vale a partir de Connected
};

} // namespace eng::net
