#pragma once
#include <engine/core/color.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>
#include <engine/scene/components.h>
#include <engine/scene/registry.h>
#include <engine/tiles/data.h>
#include <engine/tiles/library.h>

#include <cstdint>
#include <optional>

namespace eng {

// Uma imagem na cena: um retângulo no plano XY da entidade, virado para +Z. Um PNG pode ter vários quadros do mesmo
// tamanho em colunas e linhas, numerados a partir de 1, da esquerda para a direita e de cima para baixo.
struct Sprite {
    StringId image; // PNG da pasta assets; vazio = só a cor
    Color8 color;   // multiplica a imagem
    float opacity = 1;
    float width = 1; // de um quadro, multiplicado pela escala do Transform
    float height = 1;
    Vec3 offset;     // do centro da imagem em relação à entidade
    uint32_t columns = 1;
    uint32_t rows = 1;
    uint32_t frame = 1;  // o primeiro da animação, ou o único
    uint32_t frames = 1; // quantos se seguem
    float speed = 8;     // quadros por segundo
    bool loop = true;    // senão, para no último
    uint32_t times = 0;  // cada vez que aumenta, a animação recomeça
    bool flip = false;   // espelha: esquerda vira direita
    bool billboard = false; // vira sozinha para a câmera, sempre em pé
    bool smooth = false; // borra ao ampliar, para fotos e desenhos; sem isto os pontos ficam nítidos
    bool additive = false; // soma a cor ao que está atrás, em vez de cobrir: fogo, clarões, faíscas
    float glow = 1;      // 1 = as cores da imagem; 0 = só a luz da cena; acima de 1, brilha em volta
    int32_t layer = 0;   // entre as que estão à mesma distância, a maior fica na frente
    float repeatX = 1;   // quantas vezes a imagem se repete no retângulo, para fundos
    float repeatY = 1;
    float follow = 0;    // quanto acompanha a câmera, para fundos distantes: 0 = nada, 1 = presa à tela

    template <class V>
    void fields(V& v) {
        v("image", image);
        v("color", color);
        v("opacity", opacity);
        v("width", width);
        v("height", height);
        v("offset", offset);
        v("columns", columns);
        v("rows", rows);
        v("frame", frame);
        v("frames", frames);
        v("speed", speed);
        v("loop", loop);
        v("times", times);
        v("flip", flip);
        v("billboard", billboard);
        v("smooth", smooth);
        v("additive", additive);
        v("glow", glow);
        v("layer", layer);
        v("repeatX", repeatX);
        v("repeatY", repeatY);
        v("follow", follow);
    }
};

// Escolhe os quadros do Sprite conforme o movimento da entidade, como o Gait faz com modelos, e vira a imagem para
// o lado em que ela anda. A imagem fica sempre de frente para a câmera. Cada par é o primeiro quadro e quantos são.
struct SpriteGait {
    uint32_t idle = 1;
    uint32_t idleFrames = 1;
    uint32_t walk = 1;
    uint32_t walkFrames = 1;
    uint32_t jump = 0; // subindo; 0 = o mesmo de parado
    uint32_t jumpFrames = 1;
    uint32_t fall = 0; // caindo; 0 = o mesmo de subindo
    uint32_t fallFrames = 1;
    bool fourWays = false; // visto de cima: a primeira linha da imagem anda para baixo, a seguinte para cima, e a terceira para o lado
    uint32_t action = 0;   // toca uma vez, por cima do resto, cada vez que times aumenta
    uint32_t actionFrames = 1;
    uint32_t times = 0;

    template <class V>
    void fields(V& v) {
        v("idle", idle);
        v("idleFrames", idleFrames);
        v("walk", walk);
        v("walkFrames", walkFrames);
        v("jump", jump);
        v("jumpFrames", jumpFrames);
        v("fall", fall);
        v("fallFrames", fallFrames);
        v("fourWays", fourWays);
        v("action", action);
        v("actionFrames", actionFrames);
        v("times", times);
    }
};

// Um mapa de blocos, de um arquivo .tiles da pasta assets. A entidade fica no canto de baixo, à esquerda, e o mapa
// no plano XY dela. Para barrar, precisa de um Body com a forma "tiles".
struct Tiles {
    StringId asset;
    Color8 color; // multiplica a imagem
    float opacity = 1;
    float size = 1;  // de cada bloco
    float depth = 1; // quanto os blocos que barram ocupam em Z, metade para cada lado
    bool smooth = false; // como em Sprite, assim como os dois abaixo
    float glow = 1;
    int32_t layer = 0;

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("color", color);
        v("opacity", opacity);
        v("size", size);
        v("depth", depth);
        v("smooth", smooth);
        v("glow", glow);
        v("layer", layer);
    }
};

void register2dComponents(Registry& registry);

struct TileSpot {
    Entity entity; // a do Tiles
    int x = 0; // a casa
    int y = 0;
    uint16_t tile = 0; // número do bloco
    TileKind kind = TileKind::Air;
};
// O bloco em um ponto do mundo, sem contar a profundidade. Se houver mais de um mapa ali, o que barra vem antes; entre
// iguais, o de layer maior. Vazio se não houver bloco.
std::optional<TileSpot> tileAt(World& world, const TilesSource& maps, Vec3 position);
// A casa de um mapa em um ponto do mundo, mesmo que vazia ou fora dele.
TileSpot cellAt(const World& world, Entity entity, const TileMapData& map, Vec3 position);

const char* nameOf(TileKind kind); // "air", "solid", "platform", "rampRight" ou "rampLeft"

} // namespace eng
