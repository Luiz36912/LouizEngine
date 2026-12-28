#pragma once
#include <engine/core/math.h>
#include <engine/ecs/world.h>
#include <engine/scene_terrain/components.h>
#include <engine/terrain/data.h>
#include <engine/terrain/scatter.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace eng {

// Onde está cada planta de cada Plants. Só refaz o pedaço do terreno que mudou.
class PlantFields {
public:
    void begin() { ++stamp_; } // de um quadro; end() esquece quem não apareceu nele
    void end();

    // Uma planta a desenhar, com o lugar no mundo.
    struct Shown {
        Vec3 position;
        Quat rotation;
        float size = 1;
    };
    // Acrescenta as que estão até distance de eye; na beirada, elas encolhem até sumir.
    void collect(Entity entity, const Plants& plants, const TerrainData& terrain, Vec3 origin, Vec3 eye, std::vector<Shown>& shown);

private:
    struct Block {
        HeightRange range; // da base das plantas
        std::vector<PlantSpot> spots;
    };
    struct Field {
        Entity entity;
        ScatterRule rule;
        uint64_t revision = 0;
        uint32_t stamp = 0;
        uint32_t side = 0;   // blocos por lado
        float blockSize = 1;
        std::vector<Block> blocks;
    };
    void build(Field& field, const TerrainData& terrain, uint32_t x, uint32_t z);

    std::unordered_map<uint32_t, Field> fields_; // por Entity::index
    uint32_t stamp_ = 0;
};

} // namespace eng
