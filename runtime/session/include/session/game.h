#pragma once
#include <engine/animation/library.h>
#include <engine/core/json.h>
#include <engine/physics/character.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/components.h>
#include <engine/scene/objects.h>
#include <engine/scene/scene.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// O que o servidor e o cliente fazem igual em qualquer jogo. O que é próprio de um jogo
// fica na pasta dele: cenas, scripts e game.json.
namespace eng {

inline constexpr uint32_t kTickRate = 60;       // passos de simulação por segundo
inline constexpr uint32_t kSnapshotInterval = 2; // passos entre envios de estado
inline constexpr float kTickSeconds = 1.0f / kTickRate;
inline constexpr uint16_t kGamePort = 27600;
inline constexpr uint16_t kDiscoveryPort = 27601;

// Gira sem parar.
struct Spin {
    Vec3 degreesPerSecond;

    template <class V>
    void fields(V& v) {
        v("degreesPerSecond", degreesPerSecond);
    }
};

// Vai e volta entre a posição inicial e inicial + path.
struct Slide {
    Vec3 path;
    float seconds = 4; // ida e volta

    template <class V>
    void fields(V& v) {
        v("path", path);
        v("seconds", seconds);
    }
};

// Lugar onde os jogadores aparecem. Com vários, cada um usa o seguinte.
struct Spawn {
    template <class V>
    void fields(V&) {}
};

// Personagem controlado por uma pessoa. O número é a ordem de chegada.
struct Player {
    uint32_t number = 0;

    template <class V>
    void fields(V& v) {
        v("number", number);
    }
};

// Como a pessoa vê o jogo. Fica no jogador; scripts podem trocar a qualquer momento.
struct CameraRig {
    // "follow": em volta do alvo. "first": nos olhos dele. "fixed": no lugar do alvo. "flat": reta, para jogos 2D:
    // nada diminui com a distância.
    StringId mode{"follow"};
    StringId target;         // nome de uma entidade; vazio = o próprio jogador
    float height = 1.2f;     // do ponto observado, acima do centro do alvo
    float side = 0;          // só em "follow": para a direita, como sobre o ombro; negativo = esquerda
    float yaw = 20;          // giro e inclinação iniciais, em graus. Mudar aqui vira a câmera
    float pitch = -20;
    float minPitch = -80;
    float maxPitch = 30;
    bool turn = true;          // a pessoa pode girar
    bool behind = false;       // só em "follow": fica às costas do alvo e vira com ele, na inclinação pedida
    bool captureMouse = true;  // gira sem apertar nada; o mouse some. Esc solta
    float distance = 14;       // em "follow"; em "flat", quanto se vê de alto a baixo. Mudar aqui aproxima
    float minDistance = 4;     // limites da roda do mouse
    float maxDistance = 60;
    float fieldOfView = 60; // graus, de alto a baixo; não vale em "flat"
    float nearCut = 0.1f;   // nada mais perto que isto aparece, como uma parede na frente de uma câmera fixa; não vale em "flat"
    float room = 0;         // só em "follow": a folga livre que ela pede acima e abaixo do seu caminho. Assim não espia por um vão estreito, como o de uma estante
    float delay = 0;        // segundos: em "flat", para alcançar o alvo; em "follow", para chegar ao que mudou aqui. 0 = na hora
    Vec3 low;               // só em "flat": a câmera não mostra o que está fora destes cantos. Iguais = sem limite
    Vec3 high;

    template <class V>
    void fields(V& v) {
        v("mode", mode);
        v("target", target);
        v("height", height);
        v("side", side);
        v("yaw", yaw);
        v("pitch", pitch);
        v("minPitch", minPitch);
        v("maxPitch", maxPitch);
        v("turn", turn);
        v("behind", behind);
        v("captureMouse", captureMouse);
        v("distance", distance);
        v("minDistance", minDistance);
        v("maxDistance", maxDistance);
        v("fieldOfView", fieldOfView);
        v("near", nearCut);
        v("room", room);
        v("delay", delay);
        v("low", low);
        v("high", high);
    }
};

// Comando de um passo. x e z: direção no chão, em coordenadas do mundo, até 1. Sentado, x é para a direita e z, para
// a frente, cada um de -1 a 1.
struct PlayerInput {
    float x = 0;
    float z = 0;
    uint32_t actions = 0; // um bit por ação apertada, na ordem de input.json
    bool seated = false;
};

// O que a pessoa vê e aponta; chega aos scripts em Controls.
struct PlayerView {
    Vec3 look{0, 0, -1}; // direções de comprimento 1
    Vec3 eye;
    Vec3 pointer{0, 0, -1};
    bool loading = false; // o aparelho ainda lê modelos ou imagens que já deviam aparecer
};

struct SoundEvent {
    StringId asset;
    Vec3 position;
    float volume = 1;
    bool placed = true; // falso: sem lugar, igual nos dois ouvidos
};

// Um passo de movimento. O cliente repete a conta do servidor para responder ao
// comando sem esperar a rede. Devolve os sons causados: pulo e pouso.
std::vector<SoundEvent> movePlayer(PhysicsWorld& physics, Entity self, const Character& character,
                                   Transform& transform, Motion& motion, PlayerInput input, bool jump,
                                   bool ghost = false); // ghost: atravessa outros personagens
// Para o Gait do personagem.
Moving movingOf(const Character& character, const PlayerInput& input, const Motion& motion);
// Asset vazio se for fraco demais ou nenhum dos dois tiver Body::hitSound.
SoundEvent impactSound(const World& world, const Contact& contact);

Registry createGameRegistry();
uint64_t protocolHash(const Registry& registry); // versões incompatíveis não se conectam


// Pasta de um jogo: game.json, input.json, scenes/, objects/, assets/, scripts/ e ui/.
struct Game {
    std::filesystem::path root;
    std::string name;
    std::string id; // da pasta do progresso: letras minúsculas, números e "-"
    std::string scene;                         // onde a partida começa: nome em scenes
    std::map<std::string, std::string> scenes; // texto de cada arquivo de scenes/, como "main.json"
    ObjectLibrary objects;
    TerrainLibrary terrains;
    TilesLibrary tiles;
    std::string script;               // da partida, em scripts/; opcional
    Json player = Json::object();     // componentes de cada jogador, como em uma cena
    std::vector<std::string> actions; // de input.json
    uint64_t rulesHash = 0;           // do que servidor e cliente precisam ter igual, além de cenas, objetos, terrenos e mapas de blocos

    bool multiplayer = true;  // oferece jogar em rede na tela inicial
    uint32_t maxPlayers = 16; // em uma partida aberta para outros, com quem a abriu
    bool variedSounds = true; // cada som sai um pouco mais grave ou mais agudo, para não soar repetido

    uint32_t actionMask(std::string_view action) const; // 0 se não existir
};
uint64_t discoveryHash(const Game& game); // na rede local, cada jogo só vê as partidas dele
uint64_t contentHash(const Game& game);   // do que servidor e cliente precisam ter igual
Game loadGame(const std::filesystem::path& root);
PhysicsWorld::MeshSource collisionMeshes(const Game& game);
void removeSpawns(World& part); // os pontos de partida de uma parte do mundo só servem para testá-la sozinha
TerrainSource terrainsOf(const Game& game); // os de agora: guarda uma cópia da lista
TilesSource tilesOf(const Game& game);      // idem
RigSource rigsOf(const Game& game);         // lê cada modelo quando for pedido

} // namespace eng
