#pragma once
#include <engine/animation/animator.h>
#include <engine/animation/library.h>
#include <engine/scene_animation/foot_planter.h>
#include <engine/scene/components.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace eng {

// Primeira coisa entre from e from + path, sem contar self; vazio se nada.
using GroundProbe = std::function<std::optional<GroundPoint>(Vec3 from, Vec3 path, Entity self)>;

// Anima as entidades com Animation, Gait ou a pose de um script e sabe onde cada uma aparece, inclusive as presas a uma
// parte de outra (Attachment). Só aparência: a física não acompanha.
class SceneAnimation {
public:
    explicit SceneAnimation(RigSource rigs) : rigs_(std::move(rigs)) {}

    void update(World& world, float seconds); // uma vez por quadro
    // Depois de update(): ajusta as pernas de quem tem Feet. soleOf: altura da sola no modelo em repouso.
    void plantFeet(const World& world, float seconds, const GroundProbe& ground, const std::function<float(StringId asset)>& soleOf);
    std::span<Mat3x4> editNodes(Entity entity); // idem nodes(), para outro módulo mudar a pose depois de update()
    // Matriz de cada nó do modelo; vazio = em repouso.
    std::span<const Mat3x4> nodes(Entity entity) const;
    const Rig* rig(StringId asset) const { return rigs_(asset); }
    Vec3 velocity(Entity entity) const; // da entidade, medida entre quadros; zero se ela não for animada
    // Desloca na imagem a entidade e o que está preso a ela: o corpo dela caiu em outro lugar.
    void setShift(Entity entity, Vec3 shift);
    Vec3 shiftOf(Entity entity) const;
    Transform place(const World& world, Entity entity) const;      // da entidade
    Transform modelPlace(const World& world, Entity entity) const; // do modelo dela

private:
    struct State {
        uint32_t generation = 0;
        bool used = false;
        StringId asset;
        Animator animator;
        std::vector<Mat3x4> nodes;
        Vec3 position; // no quadro anterior, para estimar a velocidade
        bool moved = false;
        bool grounded = true;
        Vec3 seen;     // onde estava no quadro anterior, na cena
        bool placed = false;
        Vec3 velocity;
        Vec3 shift;
        FootPlanter feet;
    };

    template <class T>
    void animateAll(World& world, float seconds);
    void animate(World& world, Entity entity, float seconds);
    int findClip(const Rig& rig, StringId asset, StringId name);
    Transform placeAt(const World& world, Entity entity, int depth) const;
    Transform nodePlace(const World& world, Entity entity, StringId name) const; // no espaço do modelo

    RigSource rigs_;
    std::vector<State> states_; // por Entity::index
    bool attachments_ = false;
    std::set<std::pair<uint32_t, uint32_t>> missing_; // modelo e nome já avisados
};

} // namespace eng
