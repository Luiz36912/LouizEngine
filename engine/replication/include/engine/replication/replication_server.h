#pragma once
#include <engine/core/bytes.h>
#include <engine/ecs/world.h>
#include <engine/scene/registry.h>

#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eng {

// Mantém as entidades com Networked iguais em todos os clientes. Envia só os
// componentes que mudaram e repete até a confirmação; a perda de um pacote nunca trava os demais.
// Quem carregou a mesma cena não recebe de novo o que está nela. O mesmo vale para as partes do mundo, que ocupam faixas de
// números logo depois dos da cena: cada cliente só recebe o que se passa nas que ele tem. E o que tem Audience só vai a quem o vê: para os
// outros, some, e volta inteiro se passarem a vê-lo.
class ReplicationServer {
public:
    struct Range { // de números de rede
        uint32_t first = 0;
        uint32_t count = 0;
    };
    // Um pedaço do estado, para enviar sem garantia de entrega.
    struct Update {
        ByteWriter data;
        uint32_t tag = 0; // devolva em delivered() quando for confirmado
    };

    // world deve estar como saiu do arquivo e viver mais que este objeto.
    ReplicationServer(World& world, const Registry& registry, uint32_t sceneCount);

    // Chame uma vez por passo que será enviado, com tick crescente a partir de 1.
    // Dá número às entidades criadas com Networked{0}.
    void capture(uint32_t tick);

    // O mundo tem outra cena: quem está conectado não conhece mais nada. Chame com o mundo como saiu do arquivo.
    // parts: em ordem, a partir de sceneCount + 1, sem buracos; começam todas fora do mundo.
    void restart(uint32_t sceneCount, std::vector<Range> parts = {});

    // A parte entrou no mundo; as entidades ainda devem estar como no arquivo.
    void openPart(size_t part, std::span<const Entity> entities);
    void closePart(size_t part); // saiu do mundo, já destruída: os clientes não são avisados de cada entidade
    // O cliente tem, ou não tem mais, a parte carregada como no arquivo.
    void show(uint32_t peer, size_t part);
    void hide(uint32_t peer, size_t part);
    bool changed(uint32_t networkId) const; // desde que saiu do arquivo, até o último capture()

    void addPeer(uint32_t peer, Entity person = {}); // se já houver, nada muda. person: quem ela é, para Audience
    void removePeer(uint32_t peer);
    // Até maxUpdates pedaços de no máximo maxSize bytes; o restante vai nas próximas.
    std::vector<Update> collect(uint32_t peer, double now, size_t maxUpdates, size_t maxSize);
    void delivered(uint32_t peer, uint32_t tag);

private:
    struct Part { // um componente
        std::vector<std::byte> bytes;
        uint32_t version = 0;
    };
    struct Record {
        std::vector<Part> parts; // na ordem do Registry; por último, o número de rede do pai
        uint64_t mask = 0;       // partes presentes
        bool alive = false;
        uint32_t version = 0; // tick da última mudança; 0 = como na cena
        uint32_t seen = 0;
        uint32_t parent = 0;     // número de rede
        int32_t part = -1;       // em que parte está, ou está preso; -1 = nenhuma
        Entity entity;
        bool limited = false;    // há quem não a veja
    };
    struct Known {
        uint32_t acknowledged = 0;
        uint32_t sent = 0;
        double sentAt = -1e9;
        bool shown = true;  // vê a entidade; se não, só precisa saber que ela sumiu
        uint32_t since = 0; // o passo em que passou a ver ou deixou de ver; antes dele, nada do que sabia vale

        uint32_t wanted(const Record& record) const { return shown && record.version > since ? record.version : since; }
    };
    struct Peer {
        Entity person;
        std::unordered_map<uint32_t, Known> known; // por número de rede
        std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> inFlight; // tag -> (número, versão)
        uint32_t nextTag = 1;
        uint32_t resumeAt = 0; // onde a última coleta parou
        std::vector<bool> shown; // por parte
    };

    bool update(Record& record, Entity entity, uint32_t tick);
    void forgetDestroyed();
    static void forget(Peer& peer, uint32_t networkId); // o que está a caminho: uma confirmação atrasada não pode valer
    int32_t partOf(uint32_t networkId) const; // só pelo número
    int32_t place(const Record& record) const; // de quem está preso a algo

    World& world_;
    const Registry& registry_;
    uint32_t mainCount_;  // da cena, sem as partes
    uint32_t sceneCount_; // com elas
    std::vector<Range> parts_;
    uint32_t nextId_;
    uint32_t tick_ = 0; // do último capture()
    std::map<uint32_t, Record> records_; // ordenado, para retomar a coleta
    ByteWriter scratch_;
    std::unordered_map<uint32_t, Peer> peers_;
};

} // namespace eng
