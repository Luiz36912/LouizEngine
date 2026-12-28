#pragma once
#include <session/game.h>

#include <engine/crypto/crypto.h>
#include <engine/gui/resolve.h>
#include <engine/network/client.h>
#include <engine/replication/replication_client.h>
#include <engine/streaming/builder.h>
#include <engine/streaming/parts.h>

#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace eng {

struct JoinOptions {
    std::optional<crypto::KeyPair> identity; // de loadKey(); sem ela, o progresso não é guardado
    std::string password;
    std::string expectedServer; // crypto::fingerprint() do servidor; vazio aceita qualquer um
};

// A partida vista por um jogador. Por quadro: receive(), step() a cada 1 / kTickRate
// segundos, present() e flush().
class ClientSession {
public:
    // io deve viver mais que este objeto.
    ClientSession(const Game& game, net::PacketIo& io, const net::Address& server, net::Seconds now,
                  const JoinOptions& options = {});

    void receive(net::Seconds now);
    void step(PlayerInput input, const PlayerView& view = {});
    // Prepara as posições para desenhar; alpha é a fração do próximo passo.
    void present(net::Seconds now, float alpha);
    void flush(net::Seconds now) { network_.flush(now); }

    bool closed() const { return network_.state() == net::Client::State::Closed; }
    const std::string& closeReason() const { return error_.empty() ? network_.closeReason() : error_; }
    net::Client::Problem problem() const { return network_.problem(); }
    std::string serverFingerprint() const { return crypto::fingerprint(network_.serverKey()); } // depois de joined()
    bool joined() const { return world().alive(player()); } // false também enquanto troca de cena
    net::Seconds roundTrip();

    Entity player() const; // inválida até joined()
    World& world() { return scene_.world; }
    const World& world() const { return scene_.world; }
    uint32_t sceneNumber() const { return sceneNumber_; } // aumenta a cada troca de cena
    const SceneSettings& settings() const { return scene_.settings; }
    const PhysicsWorld& physics() const { return physics_; }
    // O veículo que a pessoa dirige; inválida se nenhum. Os comandos dela passam a ser lados e gás, e não uma direção.
    Entity vehicle() const { return drive_ ? drive_->vehicle : Entity{}; }
    bool seated() const { return joined() && world().has<Seated>(player()); }
    std::vector<SoundEvent> takeSounds(); // para tocar agora
    const GuiState& gui() const { return gui_; } // o que mostrar nas telas do jogo
    void setLocalValue(std::string name, Json value) { gui_.local.insert_or_assign(std::move(name), std::move(value)); } // GuiState::local
    void click(const GuiClick& click);

private:
    struct NumberedInput {
        uint32_t number = 0;
        PlayerInput input;
    };

    // Previsão do veículo que a pessoa dirige.
    struct Drive {
        uint32_t id = 0;
        Entity vehicle;
        VehicleState state;
        struct Step {
            uint32_t number = 0; // do comando
            VehicleState state;  // depois dele
        };
        std::deque<Step> steps;  // os que o servidor ainda não confirmou
        Vec3 previous;           // no passo anterior, para suavizar entre passos
        Quat previousRotation;
        Vec3 correction;         // erro da previsão, desfeito aos poucos na imagem
        Quat rotationCorrection;
    };

    // Veículo que a pessoa acabou de deixar: a imagem vai aos poucos da previsão para onde a rede o mostra, atrás.
    struct Left {
        Entity vehicle;
        Transform shown; // no quadro anterior
        Vec3 velocity;   // ao descer
        bool measured = false;
        Vec3 offset;
        Quat turn;
    };

    std::vector<SoundEvent> move(PlayerInput input); // aplica à previsão
    void correctDrive(uint32_t id, const VehicleState& state, uint32_t confirmed);
    void stopDriving();
    void stepDrive(uint32_t number, const PlayerInput& input);
    void presentDrive(float alpha, float seconds);
    void presentLeft(float seconds);
    void presentSeated();
    void handle(ByteReader in, net::Seconds now);
    void handleSnapshot(ByteReader& in, net::Seconds now);
    void handlePart(ByteReader& in);
    void startParts();
    void enterPart(PartBuilder::Built built);
    void leavePart(uint32_t index, uint32_t tick);
    bool openScene(uint32_t number, const std::string& name);
    void failWith(std::string reason);

    Registry registry_;
    std::map<std::string, std::string> scenes_;
    ObjectLibrary objects_;
    std::string sceneName_;
    uint32_t sceneNumber_ = 0; // de Welcome; 0 = ainda não veio
    Scene scene_;
    uint64_t gameHash_;
    bool keepProgress_;
    uint32_t jump_; // bits em PlayerInput::actions
    uint32_t handbrake_;
    PhysicsWorld physics_;
    ReplicationClient replication_;
    net::Client network_;

    // As partes do mundo que o servidor mandou carregar.
    struct Part {
        PartPlan plan;
        uint32_t tick = 0; // da última ordem de carregar; 0 = não é para tê-la
        bool here = false;
        std::vector<Entity> entities;
    };
    PartFiles partFiles_{scenes_, objects_};
    std::vector<Part> parts_;
    PartBuilder builder_{registry_, scenes_, objects_, {.prepare = [this](World& part) { removeSpawns(part); physics_.prepare(part); }, .describe = false}};

    std::string error_;
    uint32_t playerId_ = 0;

    // Relógio do servidor estimado, em ticks: now * kTickRate + clockOffset_.
    std::optional<double> clockOffset_;
    uint32_t newestTick_ = 0;

    // Previsão do próprio personagem.
    uint32_t lastInput_ = 0;
    PlayerInput lastMove_;
    std::deque<NumberedInput> unconfirmed_;
    std::optional<Transform> predicted_;
    Motion motion_;
    Transform previous_; // no passo anterior, para suavizar entre passos
    Vec3 correction_;    // erro da previsão, desfeito aos poucos na imagem
    net::Seconds lastPresent_ = 0;

    std::optional<Drive> drive_;
    std::optional<Left> left_;

    std::vector<SoundEvent> sounds_;
    GuiState gui_;
    std::string guiPieces_; // de uma mudança que ainda não chegou inteira
};

} // namespace eng
