#pragma once
#include <engine/scene/components.h>
#include <engine/scene/objects.h>
#include <engine/scene/registry.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Céu, luz, música e limites.
struct SceneSettings {
    Vec3 sunDirection{0.45f, 0.75f, 0.35f}; // aponta para o sol
    Vec3 sunColor{0.85f, 0.80f, 0.70f};     // cores de luz são lineares e podem passar de 1
    Vec3 skyColor{0.20f, 0.44f, 0.86f};    // no alto
    Vec3 horizonColor{0.62f, 0.77f, 0.92f}; // e na névoa
    Vec3 ambientSky{0.30f, 0.36f, 0.46f}; // luz indireta vinda de cima
    Vec3 ambientGround{0.17f, 0.15f, 0.13f};
    float indirectLight = 1; // quanto a luz que bate nas coisas ilumina as outras; 0 = a do ambiente chega igual em todo lugar
    float shadowDistance = 200;
    float fogDistance = 700; // aqui quase tudo já sumiu na névoa; 0 = sem névoa
    float exposure = 1;      // clareia ou escurece a imagem toda
    float bloom = 0.6f;      // brilho em volta do que passa do branco
    StringId music; // toca em repetição
    float musicVolume = 0.5f;
    float fallLimit = -40; // abaixo disto, objetos somem e jogadores renascem

    template <class V>
    void fields(V& v) {
        v("sunDirection", sunDirection);
        v("sunColor", sunColor);
        v("skyColor", skyColor);
        v("horizonColor", horizonColor);
        v("ambientSky", ambientSky);
        v("ambientGround", ambientGround);
        v("indirectLight", indirectLight);
        v("shadowDistance", shadowDistance);
        v("fogDistance", fogDistance);
        v("exposure", exposure);
        v("bloom", bloom);
        v("music", music);
        v("musicVolume", musicVolume);
        v("fallLimit", fallLimit);
    }
};

struct Scene {
    World world;
    SceneSettings settings;
    uint32_t networkedCount = 0; // Networked::id vai de 1 até este número
};

// Lança std::runtime_error indicando a entidade com problema.
Scene loadScene(const Registry& registry, std::string_view json, const ObjectLibrary& objects = {});
// Põe outra cena no lugar, no mesmo mundo: destrói tudo menos keep. Se lançar, a atual fica como estava.
void replaceScene(const Registry& registry, std::string_view json, const ObjectLibrary& objects, Scene& scene,
                  std::span<const Entity> keep = {}, const std::function<void(const Scene&)>& check = {}); // check pode lançar
// Uma cena para juntar a outra: o que está na raiz fica em relação a place, e os números de rede começam em firstId.
// Em um mundo novo, os índices das entidades seguem a ordem do arquivo.
Scene loadPart(const Registry& registry, std::string_view json, const ObjectLibrary& objects, const Transform& place, uint32_t firstId);
// Passa para world tudo o que saiu de loadPart(). Devolve as entidades na ordem do arquivo.
std::vector<Entity> adopt(World& world, World&& part);
uint64_t sceneHash(std::string_view json); // igual com quebras de linha Windows ou Linux

// Só o que difere do valor padrão, para o arquivo ficar curto.
std::string saveScene(const Registry& registry, const World& world, const SceneSettings& settings);

// Partes de um arquivo de cena, para o editor. Uma entidade é {"networked", "components",
// "children"}, já sem cópias de ObjectLibrary; as duas primeiras funções ignoram os filhos.
Json saveEntity(const Registry& registry, const World& world, Entity entity);
Json saveTree(const Registry& registry, World& world, Entity root); // com os filhos, para loadTree()
Entity loadEntity(const Registry& registry, const Json& source, World& world);
Entity loadTree(const Registry& registry, const Json& source, World& world); // com os filhos; devolve a raiz
const Json& sceneEntities(const Json& scene); // confere a versão do arquivo
Json changes(const Json& value, const Json& base); // só os campos com valor diferente
std::string sceneText(Json entities, const SceneSettings& settings);

} // namespace eng
