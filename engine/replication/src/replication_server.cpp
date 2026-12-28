#include <engine/replication/replication_server.h>

#include <engine/scene/audience.h>
#include <engine/scene/components.h>

#include <algorithm>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {
constexpr double kResendAfter = 0.15; // segundos sem confirmação
constexpr uint32_t kMaxInFlight = 2048;
constexpr size_t kEntryHeader = 4 + 4 + 2;
constexpr size_t kMasks = 6 + 6;

void writeMask(ByteWriter& out, uint64_t mask) { // 48 bits
    out.u32(static_cast<uint32_t>(mask));
    out.u16(static_cast<uint16_t>(mask >> 32));
}
} // namespace

ReplicationServer::ReplicationServer(World& world, const Registry& registry, uint32_t sceneCount)
    : world_(world), registry_(registry), mainCount_(0), sceneCount_(0), nextId_(1) {
    restart(sceneCount);
}

void ReplicationServer::restart(uint32_t sceneCount, std::vector<Range> parts) {
    mainCount_ = sceneCount_ = sceneCount;
    parts_ = std::move(parts);
    for (const Range& part : parts_) sceneCount_ += part.count;
    nextId_ = sceneCount_ + 1;
    records_.clear();
    for (auto& [id, peer] : peers_) { // nextTag continua: uma confirmação atrasada não pode valer para a cena nova
        peer.known.clear();
        peer.inFlight.clear();
        peer.resumeAt = 0;
        peer.shown.assign(parts_.size(), false);
    }
    capture(0);
}

int32_t ReplicationServer::partOf(uint32_t networkId) const {
    if (networkId <= mainCount_ || networkId > sceneCount_) return -1;
    const auto next = std::ranges::upper_bound(parts_, networkId, {}, &Range::first);
    return static_cast<int32_t>(next - parts_.begin()) - 1; // a última que começa até ele; as vazias ficam antes
}

int32_t ReplicationServer::place(const Record& record) const {
    uint32_t above = record.parent;
    for (int depth = 0; above != 0 && depth < 64; ++depth) {
        if (const int32_t part = partOf(above); part >= 0) return part;
        const auto found = records_.find(above);
        above = found == records_.end() ? 0 : found->second.parent;
    }
    return -1;
}

void ReplicationServer::openPart(size_t part, std::span<const Entity> entities) {
    for (const Entity entity : entities) {
        const Networked* networked = world_.find<Networked>(entity);
        if (!networked) continue;
        Record& record = records_[networked->id] = {};
        update(record, entity, 0);
        record.part = static_cast<int32_t>(part);
    }
}

void ReplicationServer::closePart(size_t part) {
    for (auto& [id, peer] : peers_)
        if (peer.shown[part]) hide(id, part);
    const Range range = parts_[part];
    records_.erase(records_.lower_bound(range.first), records_.lower_bound(range.first + range.count));
}

void ReplicationServer::show(uint32_t peer, size_t part) {
    if (const auto found = peers_.find(peer); found != peers_.end()) found->second.shown[part] = true;
}

void ReplicationServer::hide(uint32_t peerId, size_t part) {
    const auto found = peers_.find(peerId);
    if (found == peers_.end() || !found->second.shown[part]) return;
    Peer& peer = found->second;
    peer.shown[part] = false;
    // Se voltar, começa do arquivo: uma confirmação atrasada não pode valer.
    const auto inside = [&](uint32_t id) {
        const auto record = records_.find(id);
        return record != records_.end() ? record->second.part == static_cast<int32_t>(part) : partOf(id) == static_cast<int32_t>(part);
    };
    std::erase_if(peer.known, [&](const auto& entry) { return inside(entry.first); });
    for (auto& [tag, entries] : peer.inFlight) std::erase_if(entries, [&](const auto& entry) { return inside(entry.first); });
}

bool ReplicationServer::changed(uint32_t networkId) const {
    const auto found = records_.find(networkId);
    return found == records_.end() || !found->second.alive || found->second.version != 0;
}

// Compara com o estado guardado; devolve se algo mudou.
bool ReplicationServer::update(Record& record, Entity entity, uint32_t tick) {
    const auto& types = registry_.types();
    record.parts.resize(types.size() + 1);
    bool changed = !record.alive;
    uint64_t mask = 0;
    const auto store = [&](size_t i) { // o que está em scratch_
        const uint64_t bit = uint64_t{1} << i;
        mask |= bit;
        Part& part = record.parts[i];
        if ((record.mask & bit) && std::ranges::equal(part.bytes, scratch_.data())) return;
        part.bytes.assign(scratch_.data().begin(), scratch_.data().end());
        part.version = tick;
        changed = true;
    };
    for (size_t i = 0; i < types.size(); ++i) {
        if (!types[i].saveBytes || !types[i].has(world_, entity)) continue;
        scratch_.clear();
        types[i].saveBytes(world_, entity, scratch_);
        store(i);
    }
    // Um pai fora da rede só existe na cena, que o cliente já tem.
    const Parent* parent = world_.find<Parent>(entity);
    const Networked* above = parent ? world_.find<Networked>(parent->entity) : nullptr;
    scratch_.clear();
    record.parent = above ? above->id : 0;
    scratch_.u32(record.parent);
    store(types.size());
    changed |= mask != record.mask;
    record.mask = mask;
    record.alive = true;
    return changed;
}

void ReplicationServer::capture(uint32_t tick) {
    tick_ = tick;
    bool anyAudience = false;
    world_.each<const Audience>([&](Entity, const Audience&) { anyAudience = true; });
    world_.each<Networked>([&](Entity, Networked& networked) {
        if (networked.id == 0) networked.id = nextId_++;
    });
    world_.each<const Networked>([&](Entity entity, const Networked& networked) {
        Record& record = records_[networked.id];
        record.seen = tick;
        record.entity = entity;
        const bool limited = anyAudience && eng::limited(world_, entity);
        if (update(record, entity, tick) || limited != record.limited) record.version = tick;
        record.limited = limited;
    });
    for (auto& [id, record] : records_) {
        if (record.seen == tick || !record.alive) continue;
        record = {.parts = {}, .mask = 0, .alive = false, .version = tick, .seen = record.seen, .parent = 0, .part = record.part, .entity = {}, .limited = false};
        if (id > sceneCount_) record.part = -1; // quem a tem precisa saber que ela sumiu
    }
    if (!parts_.empty())
        for (auto& [id, record] : records_)
            if (record.alive && id > sceneCount_) record.part = place(record);
    forgetDestroyed();
}

// Um cliente novo não conhece entidades criadas durante a partida, então a notícia
// da destruição só interessa a quem já estava. As da cena são lembradas para sempre.
void ReplicationServer::forgetDestroyed() {
    std::erase_if(records_, [&](const auto& entry) {
        const auto& [id, record] = entry;
        if (record.alive || id <= sceneCount_) return false;
        for (const auto& [peerId, peer] : peers_) {
            const auto known = peer.known.find(id);
            if (known != peer.known.end() && known->second.acknowledged < known->second.wanted(record)) return false;
        }
        for (auto& [peerId, peer] : peers_) peer.known.erase(id);
        return true;
    });
}

void ReplicationServer::addPeer(uint32_t peer, Entity person) {
    const auto [added, fresh] = peers_.try_emplace(peer);
    if (!fresh) return;
    added->second.person = person;
    added->second.shown.assign(parts_.size(), false);
}
void ReplicationServer::removePeer(uint32_t peer) { peers_.erase(peer); }

void ReplicationServer::forget(Peer& peer, uint32_t networkId) {
    for (auto& [tag, entries] : peer.inFlight) std::erase_if(entries, [&](const auto& entry) { return entry.first == networkId; });
}

std::vector<ReplicationServer::Update> ReplicationServer::collect(uint32_t peerId, double now, size_t maxUpdates,
                                                                  size_t maxSize) {
    std::vector<Update> updates;
    const auto found = peers_.find(peerId);
    if (found == peers_.end() || records_.empty()) return updates;
    Peer& peer = found->second;

    // Volta completa a partir de onde parou: com muita mudança, todos têm vez.
    auto next = records_.lower_bound(peer.resumeAt);
    for (size_t visited = 0; visited < records_.size(); ++visited, ++next) {
        if (next == records_.end()) next = records_.begin();
        const auto& [id, record] = *next;
        if (record.version == 0 || (record.part >= 0 && !peer.shown[static_cast<size_t>(record.part)])) continue;
        const auto existing = peer.known.find(id);
        const bool shown = !record.limited || seenBy(world_, record.entity, peer.person);
        if (existing == peer.known.end() && (!record.alive || !shown) && id > sceneCount_) continue; // nunca soube dela
        Known& known = existing != peer.known.end() ? existing->second : peer.known[id];
        if (record.alive && known.shown != shown) { // recomeça do nada
            forget(peer, id);
            known = {.shown = shown, .since = tick_};
        }
        const uint32_t version = known.wanted(record);
        if (known.acknowledged >= version) continue;
        if (known.sent == version && now - known.sentAt < kResendAfter) continue;

        // Só o que mudou depois da última versão confirmada pelo cliente; tudo, se ele não a tem.
        const bool here = record.alive && known.shown;
        const bool whole = known.acknowledged < known.since;
        uint64_t included = 0;
        size_t size = kEntryHeader;
        if (here) {
            size += kMasks;
            for (size_t i = 0; i < record.parts.size(); ++i) {
                if (!(record.mask >> i & 1) || (!whole && record.parts[i].version <= known.acknowledged)) continue;
                included |= uint64_t{1} << i;
                size += record.parts[i].bytes.size();
            }
        }
        if (size > maxSize)
            throw std::runtime_error(std::format("entidade de rede {} tem {} bytes; o limite é {}", id, size, maxSize));
        if (updates.empty() || updates.back().data.size() + size > maxSize) {
            if (updates.size() == maxUpdates) {
                peer.resumeAt = id;
                break;
            }
            updates.push_back({{}, peer.nextTag++});
        }
        Update& update = updates.back();
        update.data.u32(id);
        update.data.u32(version);
        update.data.u16(static_cast<uint16_t>(size - kEntryHeader)); // 0 = destruída, ou não é para ela ver
        if (here) {
            writeMask(update.data, record.mask);
            writeMask(update.data, included);
            for (size_t i = 0; i < record.parts.size(); ++i)
                if (included >> i & 1) update.data.bytes(record.parts[i].bytes);
        }
        peer.inFlight[update.tag].emplace_back(id, version);
        known.sent = version;
        known.sentAt = now;
    }
    while (peer.inFlight.size() > kMaxInFlight) peer.inFlight.erase(peer.inFlight.begin()); // perdidos
    return updates;
}

void ReplicationServer::delivered(uint32_t peerId, uint32_t tag) {
    const auto found = peers_.find(peerId);
    if (found == peers_.end()) return;
    Peer& peer = found->second;
    const auto entries = peer.inFlight.find(tag);
    if (entries == peer.inFlight.end()) return;
    for (const auto& [id, version] : entries->second)
        if (const auto known = peer.known.find(id); known != peer.known.end())
            known->second.acknowledged = std::max(known->second.acknowledged, version);
    peer.inFlight.erase(entries);
}

} // namespace eng
