#pragma once
#include <engine/core/file.h>
#include <engine/scene_edit/document.h>
#include <engine/terrain/data.h>
#include <engine/tiles/data.h>
#include <session/game.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

struct NewTerrain {
    std::string name = "terreno";
    uint32_t side = 256; // quadrados
    float cell = 1;      // tamanho de cada um
    bool hills = true;   // senão, plano
    float height = 12;   // dos morros
    uint32_t seed = 1;
};

struct NewTiles {
    std::string name = "mapa";
    std::string image;      // PNG da pasta assets, com todos os blocos
    uint32_t tileSize = 16; // de cada um na imagem, em pontos
    uint32_t width = 64;    // do mapa, em casas
    uint32_t height = 24;
};

// O jogo aberto: a cena ou o objeto reutilizável em edição e o que está selecionado.
class Workspace {
public:
    // file: como "scenes/main.json" ou "objects/door.json"; vazio = a cena onde o jogo começa. Lança
    // std::runtime_error se houver problema.
    explicit Workspace(const std::filesystem::path& root, const std::string& file = {});

    Game game;
    std::string file;
    SceneDocument document;

    // O arquivo é um original: uma cena com uma única entidade na raiz.
    bool editingObject() const { return file.starts_with("objects/"); }
    ObjectId insertParent() const; // onde pôr o que não tem lugar escolhido: dentro do original, se for um
    // O jogo com as mudanças ainda não salvas. scene é a cena a jogar enquanto um original está aberto.
    Game playable(const std::string& scene) const;

    const std::vector<ObjectId>& selection() const { return selection_; }
    ObjectId primary() const { return selection_.empty() ? kSceneRoot : selection_.back(); } // o último escolhido
    bool selected(ObjectId object) const;
    void select(std::vector<ObjectId> objects) { selection_ = std::move(objects); }
    void toggle(ObjectId object);

    // Mudanças pedidas enquanto a tela é montada: feitas todas no fim do quadro, para
    // nenhum painel ver a cena mudar no meio. Um erro vai para as mensagens.
    void later(std::function<void()> change) { pending_.push_back(std::move(change)); }
    void runPending();

    // Os painéis pedem ao Editor, que confere antes se há algo a salvar ou pergunta o nome.
    std::string openRequest;   // arquivo a abrir
    ObjectId reuseRequest = 0; // objeto a tornar reutilizável
    bool terrainRequest = false; // criar um terreno
    bool tilesRequest = false;   // criar um mapa de blocos

    // Grava objects/name com o conteúdo do objeto, que vira uma cópia dele.
    void makeReusable(ObjectId object, const std::string& name);

    // Um terreno do jogo, para mudar; save() grava. Lança std::runtime_error se não existir.
    std::shared_ptr<TerrainData> editTerrain(StringId asset);
    // Grava assets/terrains/name.terrain e põe um objeto com ele na cena. Lança std::runtime_error se não der.
    void createTerrain(const NewTerrain& options);

    // O mesmo para os mapas de blocos: assets/tiles/name.tiles.
    std::shared_ptr<TileMapData> editTiles(StringId asset);
    void createTiles(const NewTiles& options);

    // O arquivo foi alterado por outro programa desde que foi lido ou salvo?
    bool changedOutside() const;
    void save();

private:
    std::filesystem::path path() const { return game.root / fromUtf8(file); }

    struct EditedTerrain {
        std::shared_ptr<TerrainData> data; // o mesmo de game.terrains
        uint64_t saved = 0; // TerrainData::revision() do arquivo
    };

    struct EditedTiles {
        std::shared_ptr<TileMapData> data; // o mesmo de game.tiles
        uint64_t saved = 0;
    };

    std::vector<ObjectId> selection_;
    std::map<std::string, EditedTerrain> terrains_;
    std::map<std::string, EditedTiles> tiles_;
    std::vector<std::function<void()>> pending_;
    std::string fileText_; // como está no disco, até onde sabemos
};

// "Lâmpada de rua" -> "lampada-de-rua"
std::string suggestedFileName(std::string_view name);
// Cena nova, com chão e ponto de partida. Lança std::runtime_error se o nome for inválido ou já existir.
void createScene(const std::filesystem::path& root, const std::string& name);

} // namespace eng
