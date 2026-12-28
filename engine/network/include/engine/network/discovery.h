#pragma once
#include <engine/network/connection.h>
#include <engine/network/udp_socket.h>

#include <cstdint>
#include <string>
#include <vector>

// Busca de partidas na rede local: o cliente pergunta a todos e os servidores
// respondem com nome e endereço.
namespace eng::net {

struct FoundServer {
    std::string name;
    Address address;
    uint32_t players = 0;
    Seconds seen = 0; // quando respondeu pela última vez
};

class DiscoveryResponder {
public:
    // discovery.port é a porta de busca; gamePort, a da partida.
    DiscoveryResponder(const Address& discovery, uint64_t protocol, std::string name, uint16_t gamePort);
    void update(uint32_t players); // responde às perguntas pendentes

private:
    UdpSocket socket_;
    uint64_t protocol_;
    std::string name_;
    uint16_t gamePort_;
};

class DiscoveryClient {
public:
    // target: normalmente {kBroadcastIp, porta de busca}.
    DiscoveryClient(const Address& target, uint64_t protocol);
    void update(Seconds now); // pergunta de tempos em tempos, coleta respostas e esquece quem parou de responder
    const std::vector<FoundServer>& servers() const { return servers_; }

private:
    UdpSocket socket_;
    Address target_;
    uint64_t protocol_;
    Seconds lastQuery_ = -1e9;
    std::vector<FoundServer> servers_;
};

} // namespace eng::net
