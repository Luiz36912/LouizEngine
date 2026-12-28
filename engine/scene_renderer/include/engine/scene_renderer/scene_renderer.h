#pragma once
#include <engine/core/color.h>
#include <engine/core/image.h>
#include <engine/ecs/world.h>
#include <engine/renderer/renderer.h>
#include <engine/scene/scene.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_2d/sprite_player.h>
#include <engine/scene_animation/scene_animation.h>
#include <engine/scene_debris/scene_debris.h>
#include <engine/scene_particles/scene_particles.h>
#include <engine/terrain/library.h>
#include <engine/tiles/library.h>

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace eng {

struct Bounds { // caixa alinhada aos eixos
    Vec3 low;
    Vec3 high;
};

class AssetLoader;
class PlantFields;
struct LoadedFile;

// Desenha as entidades com Transform e Model, os terrenos com suas plantas, as imagens, os mapas de blocos e as luzes da cena. Modelos e texturas são lidos no
// primeiro uso: quando a cena começa, na hora; depois, em segundo plano, e o objeto só aparece quando estão prontos. Os
// que passam um minuto sem uso são esquecidos. Um arquivo com problema vira um cubo magenta.
class SceneRenderer {
public:
    // device deve viver mais que este objeto.
    SceneRenderer(rhi::Device& device, const std::filesystem::path& shaderDir, std::filesystem::path assetDir,
                  const GraphicsOptions& options = {}, TerrainSource terrains = {}, TilesSource tiles = {});
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    // Antes de cada render(); move também as partículas. physics: a do cliente; sem ela, os pés não acompanham o chão e
    // nada cai nem se parte. scene: um número que muda quando a cena é trocada.
    void animate(World& world, float seconds, const PhysicsWorld* physics = nullptr, uint32_t scene = 0);
    const SceneDebris& debris() const { return debris_; }
    const SceneAnimation& animation() const { return animation_; }
    // hidden não é desenhada, nem o que estiver preso a ela. solid e overlay: caixas a mais, opacas e transparentes.
    RenderStats render(rhi::CommandList& commands, const Camera& camera, const SceneSettings& settings, World& world,
                       const RenderTarget& target = {}, Entity hidden = {}, std::span<const Instance> solid = {},
                       std::span<const Instance> overlay = {});
    // Texturas no lugar das dos modelos destas entidades, como as de vídeos, até a próxima chamada.
    struct Screen {
        Entity entity;
        rhi::TextureHandle texture;
    };
    void setScreens(std::vector<Screen> screens) { screens_ = std::move(screens); }
    void setOptions(const GraphicsOptions& options) { renderer_.setOptions(options); } // fora de render()
    Bounds bounds(StringId asset); // de um modelo, sem escala nem animação; carrega se preciso
    // Onde o modelo da entidade aparece, inclusive preso a uma parte de outro.
    Transform modelPlace(const World& world, Entity entity) const { return animation_.modelPlace(world, entity); }
    // Onde aparece a imagem da entidade, vista desta câmera: um retângulo de 1 x 1 em volta da origem, com a escala.
    Transform spritePlace(const World& world, Entity entity, const Sprite& sprite, const Camera& camera) const;
    Transform tilesPlace(const World& world, Entity entity, const Tiles& tiles, const TileMapData& map) const; // idem, do mapa inteiro
    uint32_t texture(StringId asset, bool color); // de um PNG da pasta assets; color = false: dados, como relevo. 0 se vazio, com problema ou ainda não lido
    const Rig* rig(StringId asset); // nullptr se o modelo não tiver animações ou ainda não foi lido
    size_t loading() const { return pending_; } // arquivos que faltam

private:
    struct Part {
        MeshHandle mesh;
        Color8 color;
        uint32_t texture = 0;
        uint32_t normalMap = 0;
        uint32_t surfaceMap = 0;
        float roughness = 0.8f;
        float metallic = 0;
        float glow = 0;
        bool tinted = true;
    };
    struct LoadedModel {
        std::vector<Part> parts;
        Bounds bounds;
        std::optional<Rig> rig;
        std::optional<RagdollPlan> ragdoll; // só com rig
        std::vector<Mat3x4> bones; // só com rig: a pose de repouso e, a cada quadro, as das entidades animadas
        std::vector<Vec4> spheres;     // LoadedFile::spheres
        std::vector<float> shapeReach; // idem
        std::vector<uint32_t> paints, tints;  // os de Batch neste quadro
        std::vector<float> weights, reaches;  // idem; weights começa sempre pelos de repouso
        std::vector<uint32_t> textures; // dele
        double usedAt = 0;
        bool kept = false; // outros usam as malhas ou texturas dele
    };

    // Um modelo já partido, em um certo tamanho.
    struct Shattered {
        std::vector<Shard> shards;
        std::vector<LoadedModel> looks; // um por pedaço; a última parte é o lado de dentro
    };
    const std::vector<Shard>* shards(StringId asset, Vec3 scale, uint32_t pieces);
    void addChunks();
    SceneDebris::Sources debrisSources();
    LoadedModel& model(StringId asset);  // lê agora se preciso
    LoadedModel* shown(StringId asset); // nullptr se ainda está sendo lido
    LoadedModel finish(StringId asset, LoadedFile&& file);
    void keep(StringId asset, LoadedModel&& loaded);
    void finishLoads();
    void forgetUnused();
    // Índice da pose da entidade em LoadedModel::bones. paint: Model::paint.
    uint32_t addPose(LoadedModel& model, const World& world, Entity entity, std::string_view paint) const;
    // Junta as partes de um modelo às listas do quadro. texture e relief: no lugar dos do modelo; 0 = os dele. studio: a luz só dele, contada de 1.
    // shift: Instance::shift.
    void addParts(std::span<const Part> parts, uint32_t pose, const Transform& place, Color8 color, uint32_t texture, uint32_t relief,
                  const Material* material, uint32_t studio = 0, uint32_t shift = 0);
    void flow(World& world, float seconds); // Material::flowX e flowY
    uint32_t shiftOf(Entity entity) const;  // Instance::shift
    uint32_t addStudio(const Studio& studio);
    void addTerrains(World& world, Vec3 eye);
    void addSprites(World& world, const Camera& camera);
    bool hides(const World& world, Entity entity) const; // hidden, ou preso a ela
    struct Texture {
        enum class State { None, Waiting, Ready } state = State::None;
        uint32_t id = 0;
        double usedAt = 0;
    };
    uint32_t load(const ImageData& image, bool color);
    void keepTexture(StringId asset, bool color, const LoadedFile& file);
    std::vector<Texture>& textures(bool color) { return color ? colorTextures_ : dataTextures_; }

    rhi::Device& device_;
    Renderer renderer_;
    std::filesystem::path assetDir_;
    std::unique_ptr<AssetLoader> loader_;
    std::vector<bool> waiting_; // por StringId::value(): modelos pedidos e ainda não lidos
    size_t pending_ = 0;        // modelos e imagens, idem
    size_t missing_ = 0;        // quantas vezes, neste quadro, algo pedido não estava pronto
    bool background_ = false;   // a cena já começou
    float sceneAge_ = 0;
    double clock_ = 0;
    double checkedAt_ = 0;
    std::vector<Screen> screens_; // poucas
    MeshHandle cube_;
    std::vector<std::unique_ptr<LoadedModel>> models_; // por StringId::value()
    std::vector<const LoadedModel*> meshOwners_;       // por MeshHandle::id; só malhas com ossos
    SceneAnimation animation_;
    SceneParticles particles_;
    struct Flow { // quanto a textura de uma entidade já correu, de 0 até antes de 1
        uint32_t generation = 0;
        float x = 0;
        float y = 0;
    };
    std::vector<Flow> flows_; // por Entity::index, até a última que já correu
    std::map<std::tuple<uint32_t, int, int, int, uint32_t>, std::unique_ptr<Shattered>> shattered_;
    std::map<const std::vector<Shard>*, const Shattered*> shardOwners_;
    uint32_t scene_ = 0;
    TerrainSource terrains_;
    std::unique_ptr<PlantFields> plants_;
    TilesSource tiles_;
    SceneDebris debris_;
    SpritePlayer sprites_;
    float time_ = 0;
    Entity hidden_; // neste quadro
    std::vector<Texture> colorTextures_; // por StringId::value()
    std::vector<Texture> dataTextures_;  // idem

    // Refeitos a cada quadro. As listas de objetos vêm em pares, por MeshHandle::id: a segunda é dos que têm escala negativa.
    std::vector<std::vector<Instance>> opaque_;
    std::vector<std::vector<Instance>> transparent_;
    std::vector<Batch> opaqueBatches_;
    std::vector<Batch> transparentBatches_;
    std::vector<Lamp> lamps_;
    std::vector<StudioLights> studios_;
    std::vector<ParticleBatch> particleBatches_;
    std::vector<SpriteDraw> spriteDraws_;
    std::vector<TilesPtr> shownTiles_; // os dados de spriteDraws_, idem
    std::vector<TerrainPtr> shownTerrains_; // os dados de terrainBatches_ vivem até o próximo quadro
    std::vector<TerrainBatch> terrainBatches_;
    std::vector<std::vector<GrassLook>> grass_; // um por item de terrainBatches_
};

} // namespace eng
