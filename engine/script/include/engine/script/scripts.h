#pragma once
#include <engine/animation/library.h>
#include <engine/ecs/world.h>
#include <engine/gui/store.h>
#include <engine/physics/physics_world.h>
#include <engine/save/save_store.h>
#include <engine/scene/objects.h>
#include <engine/scene/registry.h>
#include <engine/scene_navigation/walkers.h>
#include <engine/script/script.h>
#include <engine/seating/seats.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

struct ScriptConfig {
    std::filesystem::path folder;     // onde ficam os arquivos .luau
    std::string game;                 // script da partida, sem entidade; pode ser vazio
    std::vector<std::string> actions; // nomes dos bits de Controls::down
    GuiStore* gui = nullptr;          // das funções ui.*; pessoas são Entity::index. Deve viver mais que Scripts
    SaveStore* saves = nullptr;       // das funções save.*; idem
    Walkers* walkers = nullptr;       // de entity:walkTo(); idem
    Seats* seats = nullptr;           // de entity:sit(); idem
    const ObjectLibrary* objects = nullptr;    // de world.create("nome"); idem
    std::set<std::string> scenes;              // nomes que world.loadScene() aceita
    TerrainSource terrains = {};               // de world.terrainAt()
    TilesSource tiles = {};                    // de world.tileAt()
    RigSource rigs = {};                       // de entity:parts() e entity:partAt()
    bool online = false;                       // de world.online()
    std::filesystem::path assets = {};         // de assets.read(); vazio = não há
};

// Som pedido por um script.
struct ScriptSound {
    StringId asset;
    std::optional<Vec3> position; // vazio = sem lugar: igual nos dois ouvidos, onde quer que se esteja
    float volume = 1;
    std::optional<uint32_t> listener; // índice da entidade do único jogador que o ouve; vazio = todos
};

// Algo que um script mandou quebrar.
struct ScriptBreak {
    Entity entity;
    std::optional<Vec3> point; // de onde veio a batida; vazio = do meio
    float force = 3;           // unidades por segundo
};

// O erro de sintaxe de um arquivo .luau, com nome e linha; vazio se não houver.
std::string scriptError(const std::string& name, std::string_view source);

// Executa os componentes Script do mundo e o script da partida. A linguagem e as
// funções disponíveis estão em docs/scripts.md. Um erro de script vai para o log e
// não derruba a partida; laços sem fim e excesso de memória são interrompidos.
class Scripts {
public:
    // world, registry e physics devem viver mais que este objeto.
    Scripts(World& world, const Registry& registry, PhysicsWorld& physics, ScriptConfig config);
    ~Scripts();
    Scripts(const Scripts&) = delete;
    Scripts& operator=(const Scripts&) = delete;

    // Começa os scripts novos, retoma os que esperam e chama onStep.
    void step(float seconds);

    // Avisam os scripts. Jogadores são as entidades com Controls.
    void playerJoined(Entity player);
    void playerLeft(Entity player);
    void touched(const Contact& contact);
    void seated(const Seats::Change& change); // sentou ou saiu
    void jointBroken(Entity entity);
    void shattered(Entity entity); // antes de ela sair do mundo
    void clicked(Entity player, const std::string& action, const Json& fields); // em uma tela

    // Começou uma cena, inclusive a primeira: chama onSceneStart no próximo passo, depois de encerrar os scripts
    // do que foi destruído e começar os novos. O script da partida continua o mesmo.
    void sceneStarted(const std::string& name);
    // Uma parte do mundo entrou, e no próximo passo os scripts recebem onPartLoad, ou vai sair, e recebem
    // onPartUnload agora. part: a entidade que tem o Part.
    void partLoaded(Entity part);
    void partUnloading(Entity part);
    std::optional<std::string> takeSceneRequest(); // de world.loadScene(); troque fora de step()

    std::vector<ScriptSound> takeSounds();
    std::vector<ScriptBreak> takeBreaks();

    // Se algum arquivo mudou no disco, recomeça todos os scripts; o mundo fica como
    // está. Com erro no arquivo novo, os scripts antigos continuam.
    bool reloadChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace eng
