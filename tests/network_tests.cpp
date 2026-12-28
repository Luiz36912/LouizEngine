#include "check.h"
#include "fake_network.h"

#include <engine/core/bytes.h>
#include <engine/network/client.h>
#include <engine/network/discovery.h>
#include <engine/network/loopback.h>
#include <engine/network/server.h>
#include <engine/network/udp_socket.h>

#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace eng;
using namespace eng::net;

namespace {

constexpr uint64_t kProtocol = 42;
constexpr Address kServer{1, 100};

std::vector<std::byte> number(uint32_t value) {
    ByteWriter out;
    out.u32(value);
    return {out.data().begin(), out.data().end()};
}

// Mensagens nos dois sentidos numa rede muito ruim, por mais de 65536 pacotes para
// os contadores curtos darem a volta.
void badNetwork(int steps, int expectedAtLeast) {
    FakeNetwork network;
    network.loss = 0.25;
    network.duplicate = 0.1;
    network.latency = 0.04;
    network.jitter = 0.05;
    const auto serverIo = network.open(kServer);
    const auto clientIo = network.open({2, 200});
    Server server({.protocol = kProtocol, .maxPeers = 4});
    server.listen(*serverIo);
    Client client(*clientIo, kServer, {.protocol = kProtocol}, 0);

    PeerId peer = 0;
    uint32_t sent = 0, clientReceived = 0, serverReceived = 0, unreliableReceived = 0;
    bool ordered = true, unique = true;
    std::set<uint32_t> tags;
    std::vector<bool> seen;
    for (int step = 0; step < steps; ++step) {
        network.now += 0.01;
        for (ServerEvent& event : server.receive(network.now)) {
            if (event.type == ServerEvent::Type::Connected) peer = event.peer;
            if (event.type == ServerEvent::Type::Disconnected) CHECK(!"caiu");
            if (event.type == ServerEvent::Type::Message) ordered &= ByteReader(event.message).u32() == serverReceived++;
        }
        for (const Message& message : client.receive(network.now)) {
            const uint32_t value = ByteReader(message).u32();
            if (value >= 1'000'000'000) {
                const size_t index = value - 1'000'000'000;
                if (index >= seen.size()) seen.resize(index + 1);
                unique &= !seen[index];
                seen[index] = true;
                ++unreliableReceived;
            } else {
                ordered &= value == clientReceived++;
            }
        }
        if (peer && client.state() == Client::State::Connected && step < steps - 500) {
            Connection* connection = server.find(peer);
            if (step % 2 == 0) {
                connection->sendReliable(number(sent));
                client.connection().sendReliable(number(sent));
                ++sent;
            }
            connection->sendUnreliable(number(1'000'000'000 + static_cast<uint32_t>(step)), static_cast<uint32_t>(step) + 1);
            for (const uint32_t tag : connection->takeDelivered()) unique &= tags.insert(tag).second;
        }
        server.flush(network.now);
        client.flush(network.now);
    }
    CHECK(static_cast<int>(sent) >= expectedAtLeast);
    CHECK(clientReceived == sent && serverReceived == sent); // tudo chegou
    CHECK(ordered && unique);
    const double ratio = static_cast<double>(unreliableReceived) / static_cast<double>(steps - 500);
    CHECK(ratio > 0.70 && ratio < 0.82); // perda de 25%, compensada em parte pelas duplicatas
    CHECK(tags.size() > unreliableReceived * 9 / 10 && tags.size() <= unreliableReceived);
    CHECK(server.find(peer)->roundTrip() > 0.08 && server.find(peer)->roundTrip() < 0.25);
}

void refusalsAndTimeouts() {
    FakeNetwork network;
    const auto serverIo = network.open(kServer);
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> ios;
    for (uint16_t i = 0; i < 3; ++i) ios.push_back(network.open({2, i}));
    Server server({.protocol = kProtocol, .maxPeers = 1});
    server.listen(*serverIo);
    Client accepted(*ios[0], kServer, {.protocol = kProtocol}, 0);
    Client wrongVersion(*ios[1], kServer, {.protocol = kProtocol + 1}, 0);

    int disconnects = 0;
    const auto run = [&](double seconds, std::initializer_list<Client*> clients) {
        for (const double end = network.now + seconds; network.now < end; network.now += 0.02) {
            for (const ServerEvent& event : server.receive(network.now))
                disconnects += event.type == ServerEvent::Type::Disconnected;
            server.flush(network.now);
            for (Client* client : clients) {
                client->receive(network.now);
                client->flush(network.now);
            }
        }
    };
    run(1, {&accepted, &wrongVersion});
    CHECK(accepted.state() == Client::State::Connected);
    CHECK(wrongVersion.state() == Client::State::Closed && wrongVersion.closeReason().find("versão") != std::string::npos);

    Client late(*ios[2], kServer, {.protocol = kProtocol}, network.now);
    run(1, {&accepted, &late});
    CHECK(late.state() == Client::State::Closed && late.closeReason().find("cheio") != std::string::npos);

    run(20, {&accepted}); // parado, mas vivo
    CHECK(accepted.state() == Client::State::Connected && disconnects == 0);
    run(10, {}); // o cliente some sem avisar
    CHECK(disconnects == 1 && server.peerCount() == 0);

    network.loss = 1;
    Client alone(*ios[2], kServer, {.protocol = kProtocol}, network.now);
    run(10, {&alone});
    CHECK(alone.state() == Client::State::Closed);
}

void garbage() {
    FakeNetwork network;
    const auto serverIo = network.open(kServer);
    const auto attacker = network.open({9, 9});
    const auto clientIo = network.open({2, 2});
    Server server({.protocol = kProtocol, .maxPeers = 4});
    server.listen(*serverIo);
    Client client(*clientIo, kServer, {.protocol = kProtocol}, 0);
    std::mt19937 random(5);
    int connected = 0;
    for (int i = 0; i < 20000; ++i) {
        std::vector<std::byte> packet(random() % 80);
        for (std::byte& value : packet) value = static_cast<std::byte>(random());
        if (!packet.empty()) packet[0] = static_cast<std::byte>(0xE0 + random() % 8);
        attacker->send(kServer, packet);
        attacker->send({2, 2}, packet);
        network.now += 0.005;
        for (const ServerEvent& event : server.receive(network.now)) {
            connected += event.type == ServerEvent::Type::Connected;
            CHECK(event.type == ServerEvent::Type::Connected);
        }
        server.flush(network.now);
        CHECK(client.receive(network.now).empty());
        client.flush(network.now);
    }
    CHECK(connected == 1 && client.state() == Client::State::Connected);
}

// Um servidor e clientes cujo tempo e rede o teste controla.
struct Stage {
    FakeNetwork network;
    std::vector<std::unique_ptr<FakeNetwork::Endpoint>> ios;
    std::unique_ptr<Server> server;
    std::vector<std::unique_ptr<Client>> clients;
    std::vector<std::string> atServer, atClients;
    int connected = 0, disconnected = 0;

    explicit Stage(ServerConfig config) {
        config.protocol = kProtocol;
        server = std::make_unique<Server>(config);
        server->listen(open(kServer));
    }
    PacketIo& open(Address address) { return *ios.emplace_back(network.open(address)); }
    Client& join(Address from, ClientConfig config = {}) {
        config.protocol = kProtocol;
        return *clients.emplace_back(std::make_unique<Client>(open(from), kServer, config, network.now));
    }
    void run(double seconds) {
        const auto text = [](const Message& message) {
            return std::string(reinterpret_cast<const char*>(message.data()), message.size());
        };
        for (const double end = network.now + seconds; network.now < end;) {
            network.now += 0.02;
            for (const ServerEvent& event : server->receive(network.now)) {
                connected += event.type == ServerEvent::Type::Connected;
                disconnected += event.type == ServerEvent::Type::Disconnected;
                if (event.type == ServerEvent::Type::Message) atServer.push_back(text(event.message));
            }
            server->flush(network.now);
            for (const auto& client : clients) {
                for (const Message& message : client->receive(network.now)) atClients.push_back(text(message));
                client->flush(network.now);
            }
        }
    }
};

std::span<const std::byte> bytes(std::string_view text) { return std::as_bytes(std::span(text)); }
bool open(const Client& client) { return client.state() == Client::State::Connected; }

// Quem está no meio do caminho não lê, não altera e não repete nada.
void eavesdropper() {
    Stage stage({});
    std::vector<std::pair<Address, std::vector<std::byte>>> seen;
    stage.network.tap = [&](Address from, Address, std::vector<std::byte>& packet) {
        seen.emplace_back(from, packet);
        return true;
    };
    const crypto::KeyPair person = crypto::makeKeyPair();
    Client& client = stage.join({2, 1}, {.identity = person});
    stage.run(1);
    CHECK(open(client) && stage.server->origin(1)->identity == person.shared);
    const std::string secret = "segredo-muito-reconhecivel";
    client.connection().sendReliable(bytes(secret));
    client.connection().sendUnreliable(bytes(secret));
    stage.server->find(1)->sendReliable(bytes(secret));
    stage.run(1);
    CHECK(stage.atServer.size() == 2 && stage.atClients.size() == 1 && stage.atClients[0] == secret);
    const auto contains = [&](std::span<const std::byte> part) {
        return std::ranges::any_of(seen, [&](const auto& entry) {
            return !std::ranges::search(entry.second, part).empty();
        });
    };
    CHECK(!contains(bytes("reconhecivel")) && !contains(std::span(person.shared).first(8)));

    // Repetir a conversa inteira, na hora e bem depois, não entrega nada nem derruba ninguém.
    const auto copies = seen;
    for (int round = 0; round < 2; ++round) {
        for (const auto& [from, packet] : copies) stage.network.open(from)->send(from == kServer ? Address{2, 1} : kServer, packet);
        stage.run(1);
        for (int i = 0; i < 200; ++i) client.connection().sendUnreliable(bytes("x"));
        stage.run(1);
        std::erase(stage.atServer, "x");
    }
    CHECK(stage.atServer.size() == 2 && stage.atClients.size() == 1 && open(client) && stage.disconnected == 0);

    // Um bit trocado em cada pacote, na ida e na volta: tudo é ignorado, e o que é confiável chega depois.
    std::mt19937 random(3);
    bool changing = true;
    stage.network.tap = [&](Address, Address, std::vector<std::byte>& packet) {
        if (changing) packet[random() % packet.size()] ^= std::byte{1} << (random() % 8);
        return true;
    };
    client.connection().sendReliable(bytes("depois"));
    stage.run(3);
    CHECK(stage.atServer.size() == 2 && open(client) && stage.disconnected == 0);
    changing = false;
    stage.run(2);
    CHECK(stage.atServer.size() == 3 && stage.atServer.back() == "depois" && open(client));

    client.close();
    stage.run(0.5);
    CHECK(stage.disconnected == 1 && stage.server->peerCount() == 0);
}

void trust() {
    const crypto::KeyPair identity = crypto::makeKeyPair();
    const crypto::Key password = crypto::passwordKey("abre-te", "jogo");
    Stage stage({.identity = identity, .password = password});
    Client& right = stage.join({2, 1}, {.password = password, .expectedServer = crypto::fingerprint(identity.shared)});
    Client& none = stage.join({3, 1});
    Client& wrong = stage.join({4, 1}, {.password = crypto::passwordKey("abre", "jogo")});
    Client& other = stage.join({5, 1}, {.password = password, .expectedServer = std::string(32, 'a')});
    stage.run(1);
    CHECK(open(right) && right.serverKey() == identity.shared && stage.connected == 1);
    CHECK(none.problem() == Client::Problem::Password && wrong.problem() == Client::Problem::Password);
    CHECK(other.problem() == Client::Problem::WrongServer);

    // Adivinhar a senha: poucas tentativas por endereço.
    int answers = 0;
    for (int i = 0; i < 300; ++i) {
        Client& guess = stage.join({9, static_cast<uint16_t>(i)}, {.password = crypto::randomKey()});
        stage.run(0.2);
        answers += guess.problem() == Client::Problem::Password;
        guess.close();
    }
    CHECK(answers > 0 && answers < 40); // em um minuto
    CHECK(open(stage.join({2, 2}, {.password = password})) == false);
    stage.run(1);
    CHECK(open(*stage.clients.back()) && stage.connected == 2); // quem está em outro endereço não é afetado
}

void crowds() {
    Stage stage({.maxPeers = 20, .maxPerAddress = 3});
    for (uint16_t i = 0; i < 5; ++i) stage.join({2, i});
    for (uint16_t i = 0; i < 5; ++i) stage.join({kLocalIp, i}); // este computador não tem limite próprio
    stage.run(1);
    CHECK(stage.connected == 8);
    CHECK(std::ranges::count_if(stage.clients, [](const auto& client) {
              return client->closeReason().find("demais") != std::string::npos;
          }) == 2);
}

// Enxurradas de quem não tem conexão: uma pessoa de verdade ainda consegue entrar e jogar.
void floods() {
    Stage stage({.maxPeers = 4});
    std::mt19937 random(8);
    size_t received = 0, sent = 0;
    stage.network.tap = [&](Address from, Address to, std::vector<std::byte>& packet) {
        if (from == kServer && to.ip >= 100) sent += packet.size();
        if (to == kServer && from.ip >= 100) received += packet.size();
        return to.ip < 100; // o endereço falso nunca recebe
    };
    const auto attack = [&](double seconds) {
        for (const double end = stage.network.now + seconds; stage.network.now < end;) {
            for (int i = 0; i < 300; ++i) {
                ByteWriter packet; // formato de Request e de Hello, com endereço inventado
                packet.u8(random() % 2 ? 0xE1 : 0xE3);
                packet.u64(kProtocol);
                packet.u64(random());
                while (packet.size() < 77) packet.u8(static_cast<uint8_t>(random()));
                stage.network.open({100 + random() % 5000, static_cast<uint16_t>(random())})->send(kServer, packet.data());
            }
            stage.run(0.02);
        }
    };
    attack(0.5);
    Client& person = stage.join({2, 1});
    attack(1);
    CHECK(open(person) && stage.connected == 1);
    person.connection().sendReliable(bytes("oi"));
    attack(0.5);
    CHECK(stage.atServer.size() == 1 && stage.disconnected == 0);
    CHECK(sent < received); // não serve para aumentar um ataque a outra pessoa

    // Quem está conectado e manda sem parar é desligado; os outros continuam.
    Client& abuser = stage.join({3, 1});
    stage.run(1);
    CHECK(open(abuser));
    for (int step = 0; step < 200 && open(abuser); ++step) {
        for (int i = 0; i < 100; ++i) {
            abuser.connection().sendUnreliable(std::vector<std::byte>(kMaxMessageSize));
        }
        stage.run(0.02);
    }
    CHECK(!open(abuser) && stage.disconnected == 1 && open(person));
}

template <class F>
bool waitFor(F&& done) {
    for (int i = 0; i < 1000; ++i) {
        if (done(i * 0.002)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

// Sockets de verdade, sem sair deste computador.
void realSockets() {
    UdpSocket serverIo({kLocalIp, 0});
    UdpSocket clientIo({kLocalIp, 0});
    Server server({.protocol = kProtocol, .maxPeers = 4});
    server.listen(serverIo);
    Client client(clientIo, {kLocalIp, serverIo.port()}, {.protocol = kProtocol}, 0);
    std::string received;
    CHECK(waitFor([&](double now) {
        for (const ServerEvent& event : server.receive(now)) {
            if (event.type == ServerEvent::Type::Connected)
                server.find(event.peer)->sendReliable(std::as_bytes(std::span("oi", 2)));
        }
        server.flush(now);
        for (const Message& message : client.receive(now))
            received.assign(reinterpret_cast<const char*>(message.data()), message.size());
        client.flush(now);
        return received == "oi";
    }));

    DiscoveryResponder responder({kLocalIp, 0x6BD3}, kProtocol, "Teste", 1234);
    DiscoveryClient search({kLocalIp, 0x6BD3}, kProtocol);
    CHECK(waitFor([&](double now) {
        search.update(now);
        responder.update(3);
        return !search.servers().empty();
    }));
    if (!search.servers().empty()) {
        const FoundServer& found = search.servers().front();
        CHECK(found.name == "Teste" && found.players == 3 && (found.address == Address{kLocalIp, 1234}));
        const double seen = found.seen;
        search.update(seen + 1);
        CHECK(search.servers().size() == 1);
        search.update(seen + 60); // parou de responder
        CHECK(search.servers().empty());
    }
}

void addresses() {
    CHECK((resolve("192.168.0.5", 7) == Address{0xC0A80005, 7}));
    CHECK(resolve("10.0.0.1:99", 7).text() == "10.0.0.1:99");
    CHECK(throws<std::runtime_error>([] { resolve("10.0.0.1:99999", 7); }));
    CHECK(throws<std::runtime_error>([] { resolve("", 7); }));
    CHECK(localIp() >> 24 != 127); // 0 se não houver rede
    for (const char* local : {"127.0.0.1", "10.1.2.3", "172.16.0.1", "172.31.255.255", "192.168.1.1", "169.254.0.9"})
        CHECK(isLocalNetwork(resolve(local, 1).ip));
    for (const char* internet : {"8.8.8.8", "172.32.0.1", "172.15.0.1", "192.169.0.1", "11.0.0.1"})
        CHECK(!isLocalNetwork(resolve(internet, 1).ip));
}

} // namespace

int main() {
    badNetwork(70'000, 30'000);
    refusalsAndTimeouts();
    garbage();
    eavesdropper();
    trust();
    crowds();
    floods();
    realSockets();
    addresses();
    return testResult();
}
