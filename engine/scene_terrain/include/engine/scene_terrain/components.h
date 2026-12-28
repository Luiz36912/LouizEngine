#pragma once
#include <engine/core/color.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>
#include <engine/scene/registry.h>
#include <engine/terrain/data.h>
#include <engine/terrain/library.h>
#include <engine/terrain/scatter.h>

#include <array>
#include <cstdint>
#include <optional>

namespace eng {

// Chão com relevo, de um arquivo .terrain da pasta assets. Do Transform só vale a posição, que é o centro. Para
// barrar, precisa de um Body com a forma "terrain".
struct Terrain {
    StringId asset;
    // Os quatro chãos que se podem pintar. A cor multiplica a textura, e o relevo é um PNG de normais; os dois são opcionais.
    Color8 color1{98, 140, 68};
    Color8 color2{134, 104, 72};
    Color8 color3{120, 118, 114};
    Color8 color4{204, 184, 134};
    StringId texture1, texture2, texture3, texture4;
    StringId normalMap1, normalMap2, normalMap3, normalMap4;
    float tile = 4; // tamanho de uma repetição das texturas
    float roughness = 0.95f;
    uint32_t cliff = 3; // chão das partes íngremes, de 1 a 4; 0 = só o que foi pintado
    float cliffAngle = 38; // graus

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("color1", color1);
        v("color2", color2);
        v("color3", color3);
        v("color4", color4);
        v("texture1", texture1);
        v("texture2", texture2);
        v("texture3", texture3);
        v("texture4", texture4);
        v("normalMap1", normalMap1);
        v("normalMap2", normalMap2);
        v("normalMap3", normalMap3);
        v("normalMap4", normalMap4);
        v("tile", tile);
        v("roughness", roughness);
        v("cliff", cliff);
        v("cliffAngle", cliffAngle);
    }
};

// Capim sobre o Terrain da mesma entidade ou do pai mais próximo, onde a planta channel foi pintada. Só aparência.
struct Grass {
    uint32_t channel = 1; // de 1 a 4
    Color8 color{70, 112, 44};
    Color8 tipColor{150, 186, 84};
    float height = 0.5f;
    float width = 0.05f;
    float density = 14;  // folhas por unidade quadrada
    float distance = 60; // a partir daqui não aparece
    float sway = 1;      // quanto o vento mexe

    template <class V>
    void fields(V& v) {
        v("channel", channel);
        v("color", color);
        v("tipColor", tipColor);
        v("height", height);
        v("width", width);
        v("density", density);
        v("distance", distance);
        v("sway", sway);
    }
};

// Muitas cópias de um modelo, como árvores e pedras, espalhadas do mesmo modo que Grass. Para barrarem, use um
// Body com a forma "plants": um cilindro do tamanho dele em cada uma.
struct Plants {
    StringId asset{"cube"};
    Color8 color;
    uint32_t channel = 2; // de 1 a 4
    float spacing = 5;    // distância entre elas onde está todo pintado
    float minSize = 0.8f;
    float maxSize = 1.3f;
    float maxSlope = 30; // graus; não nascem onde é mais íngreme
    float sink = 0;      // quanto entram no chão
    float distance = 200; // a partir daqui não aparecem
    uint32_t seed = 1;    // outro número, outra arrumação

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("color", color);
        v("channel", channel);
        v("spacing", spacing);
        v("minSize", minSize);
        v("maxSize", maxSize);
        v("maxSlope", maxSlope);
        v("sink", sink);
        v("distance", distance);
        v("seed", seed);
    }
};

ScatterRule scatterRule(const Plants& plants);

void registerTerrainComponents(Registry& registry);

// A entidade com o Terrain em que esta está: ela mesma ou o pai mais próximo. Inválida se não houver.
Entity terrainOf(const World& world, Entity entity);
Vec3 terrainOrigin(const World& world, Entity terrain); // o centro, no mundo

// Quanto de cada chão aparece em um ponto, já com as partes íngremes; somam 1.
std::array<float, TerrainData::kChannels> shownGround(const Terrain& terrain, const TerrainData& data, float x, float z);

struct TerrainSpot {
    Entity entity;
    float height = 0; // no mundo
    Vec3 normal;
    uint32_t ground = 1; // de 1 a 4: o que mais aparece
};
// O terreno acima ou abaixo de um ponto do mundo; o mais alto, se houver mais de um. Vazio se não houver.
std::optional<TerrainSpot> terrainAt(World& world, const TerrainSource& terrains, Vec3 position);

} // namespace eng
