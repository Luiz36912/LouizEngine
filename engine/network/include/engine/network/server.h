#pragma once
#include <engine/crypto/crypto.h>
#include <engine/network/connection.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace eng::net {

using PeerId = uint32_t; // nunca reaproveitado

struct ServerEvent {
    enum class Type { Connected, Disconnected, Message };
    Type type;
    PeerId peer;
    Message message;
};

struct ServerConfig {
    uint64_t protocol = 0; // clientes com outro número são recusados
    size_t maxPeers = 16;
    size_t maxPerAddress = 8; // por endereço de internet; não vale para este computador
    crypto::KeyPair identity = crypto::makeKeyPair(); // guardada, deixa os clientes reconhecerem o servidor
    crypto::Key password{}; // de crypto::passwordKey()
};

// Aceita conexões cifradas e resiste a quem tenta esgotar memória ou processamento.
class Server {
public:
    explicit Server(const ServerConfig& config);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Atende também por este caminho (memória, UDP...). io deve viver mais que o Server.
    void listen(PacketIo& io);

    std::vector<ServerEvent> receive(Seconds now);
    void flush(Seconds now);

    Connection* find(PeerId peer);  // nullptr se já saiu
    struct Origin {
        Address address;
        crypto::Key identity; // chave pública, já provada
    };
    std::optional<Origin> origin(PeerId peer) const; // vazio se já saiu
    void disconnect(PeerId peer);   // sem gerar evento
    void close();                   // avisa e desconecta todos
    size_t peerCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng::net
