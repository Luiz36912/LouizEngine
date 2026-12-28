#pragma once
#include <session/game.h>

#include <engine/crypto/crypto.h>
#include <engine/gui/store.h>
#include <engine/network/server.h>
#include <engine/replication/replication_server.h>
#include <engine/save/save_store.h>
#include <engine/scene_navigation/walkers.h>
#include <engine/script/scripts.h>
#include <engine/seating/seats.h>

#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace eng {

class ServerParts;

struct ServerOptions {
    size_t maxPlayers = 16;
    size_t maxPerAddress = 8; // por endereço de internet
    std::filesystem::path saves; // pasta do progresso; vazia = vale só enquanto a partida existir
    std::string password; // vazia = entra quem quiser
    std::string scene;    // onde a partida começa, em scenes/; vazia = a de game.json
    bool online = false;  // outras pessoas podem entrar: o que os scripts leem em world.online()
    crypto::KeyPair identity = crypto::makeKeyPair(); // de loadKey(), para os jogadores reconhecerem o servidor
};

// A partida oficial: só ela decide o que acontece.
class ServerSession {
public:
    explicit ServerSession(const Game& game, const ServerOptions& options = {});
    ~ServerSession();

    void listen(net::PacketIo& io) { network_.listen(io); }
    void step(net::Seconds now); // um passo de 1 / kTickRate segundos
    void close(); // desconecta todos e grava o progresso
    // Relê o que mudou no disco; true se releu algo.
    bool reloadFiles();

    // Códigos de jogador (crypto::fingerprint) e endereços "a.b.c.d" que não podem jogar.
    void setBanned(std::set<std::string> banned);

    // Também pelos scripts. Os jogadores continuam; o resto do mundo é destruído. Com erro na cena nova, vai uma
    // mensagem para o log e fica a atual.
    void changeScene(const std::string& name);
    const std::string& sceneName() const { return sceneName_; }

    World& world() { return scene_.world; }
    PhysicsWorld& physics() { return physics_; }
    uint32_t tick() const { return tick_; }
    uint32_t playerCount() const { return static_cast<uint32_t>(players_.size()); }

private:
    struct PlayerState {
        Entity entity;
        std::string saveKey; // vazia = sem progresso
        uint32_t number = 0;
        uint32_t lastInput = 0;
        uint32_t allowance = 0; // comandos que ainda pode usar; impede correr mais que o permitido
        float clicks = 0;       // que ainda pode dar agora
        bool ready = false;     // já carregou a cena atual
        // Sentado, é um comando por passo, como a física: os que chegam juntos esperam a vez.
        struct Waiting {
            uint32_t number = 0;
            PlayerInput input;
        };
        std::deque<Waiting> queue;
        uint32_t received = 0;    // número do último que chegou
        PlayerInput held;         // repetido quando a rede atrasa
        size_t shortest = 0;      // a menor fila dos últimos passos: o que sobra é atraso à toa
        uint32_t countdown = 0;
    };

    void handle(const net::ServerEvent& event);
    void welcome(net::PeerId peer);
    void join(net::PeerId peer, bool keepProgress);
    void enterScene(net::PeerId peer, PlayerState& player);
    std::string claimSave(const std::string& code);
    bool banned(net::PeerId peer) const;
    void leave(net::PeerId peer);
    void addComponents(World& world, Entity entity) const; // os de game.json e o que faltar
    Vec3 spawnPoint(const PlayerState& player);
    void readInput(net::PeerId peer, PlayerState& player, ByteReader& in);
    void readClick(PlayerState& player, ByteReader& in);
    void move(net::PeerId peer, PlayerState& player, PlayerInput input);
    void ride(PlayerState& player);
    void press(PlayerState& player, const PlayerInput& input);
    void simulate();
    void updateParts();
    void waitForLoading();
    bool sees(Entity person, Entity entity) const; // e, por isso, esbarra nela
    void updateDriving();
    void moveWalkers();
    void removeFallen();
    void updateAttachments();
    void sendSound(const SoundEvent& sound, net::PeerId except = 0, std::optional<uint32_t> only = {}); // only: o índice de um jogador
    void sendSnapshots(net::Seconds now);
    void sendGui(net::Connection& connection, const PlayerState& player);
    void shatter(Entity entity, Vec3 point, float force);
    void breakThings(std::span<const Contact> contacts); // com as batidas e os pedidos dos scripts

    Registry registry_;
    std::map<std::string, std::string> scenes_;
    ObjectLibrary objects_;
    std::string sceneName_;
    uint32_t sceneNumber_ = 1; // cresce a cada troca
    uint32_t sceneTick_ = 0;   // quando a cena começou
    Scene scene_;
    PhysicsWorld physics_;
    GuiLibrary screens_;
    GuiStore gui_;
    SaveStore saves_;
    Walkers walkers_;
    Seats seats_;
    Scripts scripts_;
    Json playerComponents_;
    uint64_t gameHash_;
    uint32_t jump_; // bits em PlayerInput::actions
    uint32_t use_;
    uint32_t handbrake_;
    ReplicationServer replication_;
    std::unique_ptr<ServerParts> parts_; // o mundo carregado por partes
    net::Server network_;
    std::set<std::string> banned_;
    std::map<net::PeerId, uint32_t> waiting_; // conectados que ainda não entraram, e desde qual tick
    std::map<net::PeerId, PlayerState> players_;
    uint32_t nextPlayerNumber_ = 1;
    uint32_t tick_ = 0;
    std::vector<std::pair<Entity, uint32_t>> remains_; // o que se quebrou, e até qual tick os clientes são avisados
};

} // namespace eng
