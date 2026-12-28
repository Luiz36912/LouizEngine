#pragma once
#include <engine/core/json.h>
#include <engine/scene/components.h>
#include <engine/scene/objects.h>
#include <engine/scene/registry.h>
#include <engine/scene/scene.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace eng {

// Um pedaço do mundo: outra cena, que só existe enquanto há alguém por perto. O Transform é o meio do chão dela, e tudo
// o que está no arquivo é em relação a ele. Do arquivo não valem os "settings" nem os pontos de partida.
struct WorldPart {
    StringId scene;          // em scenes/, como "village.json"
    Vec3 size{64, 32, 64};   // a caixa que ela ocupa, do chão para cima
    float distance = 60;     // aparece para quem está a menos que isto da caixa
    StringId mode{"near"};   // "near", "always" ou "never"; scripts podem trocar
    bool remember = true;    // ao voltar, está como ficou; senão, como no arquivo
    static constexpr bool kServerOnly = true; // quem decide é o servidor

    template <class V>
    void fields(V& v) {
        v("scene", scene);
        v("size", size);
        v("distance", distance);
        v("mode", mode);
        v("remember", remember);
    }
};

void registerStreamingComponents(Registry& registry);

// Uma parte da cena aberta. Igual no servidor e nos clientes, que têm os mesmos arquivos.
struct PartPlan {
    Entity holder; // de quem tem o WorldPart
    std::string file;
    Transform place; // de quando a cena começou
    Vec3 size;
    uint32_t firstId = 0; // números de rede reservados, estando ou não carregada
    uint32_t count = 0;
};

// Quantos números de rede cada arquivo usa. Cada um é lido uma vez.
class PartFiles {
public:
    // Devem viver mais que este objeto.
    PartFiles(const std::map<std::string, std::string>& scenes, const ObjectLibrary& objects) : scenes_(scenes), objects_(objects) {}

    // As partes da cena, na ordem do arquivo. Lança std::runtime_error se faltar um arquivo ou ele também tiver partes.
    std::vector<PartPlan> plan(const Scene& scene);
    void check(const WorldPart& part) { networkedIn(part); } // lança pelo mesmo motivo

private:
    uint32_t networkedIn(const WorldPart& part);

    const std::map<std::string, std::string>& scenes_;
    const ObjectLibrary& objects_;
    std::map<std::string, uint32_t> counts_;
};

// Da caixa da parte até o ponto; 0 dentro dela.
float distanceTo(const PartPlan& part, Vec3 point);

} // namespace eng
