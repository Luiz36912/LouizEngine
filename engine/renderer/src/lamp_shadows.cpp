#include "lamp_shadows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <span>

namespace eng {
namespace {

constexpr float kWidestCone = radians(120); // acima disto, um mapa só ficaria esticado demais nas bordas
constexpr float kNearest = 0.05f;
constexpr float kFade = 0.25f; // quanto a lâmpada precisa valer a mais que a primeira sem vez para ter a sombra inteira

uint32_t facesOf(const Lamp& lamp) { return lamp.angle > 0 && lamp.angle <= kWidestCone ? 1 : LampShadows::kFaces; }

uint64_t identify(const Lamp& lamp, LampShadows::Part part) {
    const std::array values{lamp.position.x,  lamp.position.y,  lamp.position.z, lamp.direction.x,
                            lamp.direction.y, lamp.direction.z, lamp.angle,      lamp.clearance};
    return std::max<uint64_t>(mix(facesOf(lamp) + 16 * static_cast<uint32_t>(part), std::as_bytes(std::span(values))), 1);
}

} // namespace

uint64_t mix(uint64_t hash, std::span<const std::byte> data) {
    while (!data.empty()) {
        uint64_t word = 0;
        const size_t size = std::min(data.size(), sizeof(word));
        std::memcpy(&word, data.data(), size);
        hash = (hash ^ word) * 0x9E37'79B9'7F4A'7C15u;
        hash ^= hash >> 32;
        data = data.subspan(size);
    }
    return hash;
}

void LampShadows::reset(uint32_t layers, uint32_t resolution) {
    resolution_ = resolution;
    chosen_.clear();
    matrices_.assign(layers, {});
    owners_.assign(layers, 0);
    drawn_.assign(layers, 0);
}

void LampShadows::choose(Vec3 eye, std::span<const Lamp> lamps, std::span<const uint32_t> candidates,
                         std::span<const uint32_t> unseen, std::span<const float> painted, float seconds) {
    std::swap(before_, kept_);
    kept_.clear();
    const auto strengthBefore = [&](const Lamp& lamp) {
        const auto found = std::ranges::find(before_, identify(lamp, Part::Movers), &std::pair<uint64_t, float>::first);
        return found == before_.end() ? 0.0f : found->second;
    };
    chosen_.clear();
    ranked_.clear();
    if (matrices_.empty()) return;
    const auto rank = [&](std::span<const uint32_t> list, float share) {
        for (const uint32_t i : list) {
            const Lamp& lamp = lamps[i];
            if (!lamp.shadow || lamp.clearance >= lamp.range) continue;
            if (lamp.painted > 0) {
                constexpr float kStay = 1.3f; // quem já faz sombra só perde o lugar para uma bem melhor
                if (share == 1 && i < painted.size() && painted[i] > 0) ranked_.push_back({painted[i] * (strengthBefore(lamp) > 0 ? kStay : 1), i});
                continue;
            }
            const float brightness = std::max({lamp.color.x, lamp.color.y, lamp.color.z, 0.0f});
            // Do tamanho com que aparece; sem empate entre as que estão em volta da câmera.
            ranked_.push_back({share * lamp.range * std::sqrt(brightness) / (0.5f + length(lamp.position - eye)), i});
        }
    };
    rank(candidates, 1);
    rank(unseen, 0.2f);
    // Cada bloco de seis camadas serve a uma lâmpada para todos os lados ou a seis fachos.
    const size_t kept = std::min(ranked_.size(), matrices_.size() + 1);
    std::ranges::partial_sort(ranked_, ranked_.begin() + static_cast<std::ptrdiff_t>(kept), [](const Ranked& a, const Ranked& b) {
        return a.score != b.score ? a.score > b.score : a.lamp < b.lamp;
    });
    uint32_t blocks = static_cast<uint32_t>(matrices_.size()) / kFaces;
    uint32_t cones = 0; // vagas para fachos em blocos já abertos
    float limit = 0;
    for (size_t i = 0; i < kept; ++i) {
        const Lamp& lamp = lamps[ranked_[i].lamp];
        const uint32_t faces = facesOf(lamp);
        const bool twice = lamp.painted > 0;
        uint32_t opened = 0; // blocos novos de que ela precisa
        uint32_t left = cones;
        for (int part = 0; part < (twice ? 2 : 1); ++part) {
            if (faces == 1 && left > 0) {
                --left;
                continue;
            }
            ++opened;
            if (faces == 1) left = kFaces - 1;
        }
        if (opened > blocks) {
            limit = ranked_[i].score;
            break;
        }
        blocks -= opened;
        cones = left;
        chosen_.push_back({.lamp = ranked_[i].lamp, .part = twice ? Part::Movers : Part::All, .faces = faces, .strength = ranked_[i].score});
        if (twice) chosen_.push_back({.lamp = ranked_[i].lamp, .part = Part::Scenery, .faces = faces, .strength = ranked_[i].score});
    }
    for (Chosen& chosen : chosen_) {
        if (chosen.part == Part::All) {
            chosen.strength = limit > 0 ? std::clamp((chosen.strength / limit - 1) / kFade, 0.0f, 1.0f) : 1;
            continue;
        }
        constexpr float kArrive = 4; // por segundo
        const Lamp& lamp = lamps[chosen.lamp];
        chosen.strength = std::min(1.0f, std::max(strengthBefore(lamp), 0.02f) + seconds * kArrive);
        if (chosen.part == Part::Movers) kept_.emplace_back(identify(lamp, Part::Movers), chosen.strength);
    }
    std::erase_if(chosen_, [](const Chosen& chosen) { return chosen.strength <= 0; });

    // Fachos espalhados podem não deixar um bloco inteiro livre: aí todos trocam de lugar.
    if (!place(lamps, true)) place(lamps, false);
    for (Chosen& chosen : chosen_) aim(lamps[chosen.lamp], chosen);
}

bool LampShadows::place(std::span<const Lamp> lamps, bool keep) {
    constexpr uint32_t kNowhere = UINT32_MAX;
    const auto layers = static_cast<uint32_t>(matrices_.size());
    if (!keep) std::ranges::fill(owners_, uint64_t{0});
    taken_.assign(layers, false);
    const auto take = [&](Chosen& chosen, uint32_t layer) {
        chosen.layer = layer;
        for (uint32_t face = 0; face < chosen.faces; ++face) {
            taken_[layer + face] = true;
            owners_[layer + face] = identify(lamps[chosen.lamp], chosen.part);
        }
    };
    for (Chosen& chosen : chosen_) {
        const uint64_t owner = identify(lamps[chosen.lamp], chosen.part);
        chosen.layer = kNowhere;
        for (uint32_t layer = 0; layer < layers && chosen.layer == kNowhere; layer += chosen.faces) {
            bool mine = true;
            for (uint32_t face = 0; face < chosen.faces; ++face)
                mine = mine && owners_[layer + face] == owner && !taken_[layer + face];
            if (mine) take(chosen, layer);
        }
    }
    for (Chosen& chosen : chosen_) {
        if (chosen.layer != kNowhere) continue;
        uint32_t best = kNowhere;
        for (uint32_t block = 0; block < layers; block += kFaces) {
            uint32_t used = 0;
            uint32_t open = kNowhere;
            for (uint32_t i = block; i < block + kFaces; ++i) {
                if (taken_[i]) ++used;
                else if (open == kNowhere) open = i;
            }
            if (used == 0 && best == kNowhere) best = block;
            if (chosen.faces == 1 && used > 0 && open != kNowhere) { // junto com outros fachos
                best = open;
                break;
            }
        }
        if (best == kNowhere) return false;
        take(chosen, best);
    }
    return true;
}

void LampShadows::aim(const Lamp& lamp, Chosen& chosen) {
    constexpr std::array<Vec3, kFaces> kDirections{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
    const auto size = static_cast<float>(resolution_);
    const float slope = (chosen.faces == 1 ? std::tan(lamp.angle * 0.5f) : 1.0f) * size / (size - 2.0f * kMargin);
    const Mat4 projection = perspective(2 * std::atan(slope), 1, std::max(lamp.clearance, kNearest));
    for (uint32_t face = 0; face < chosen.faces; ++face) {
        const Vec3 forward = chosen.faces == 1 ? lamp.direction : kDirections[face];
        const Vec3 up = std::abs(forward.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        matrices_[chosen.layer + face] = projection * lookTo(lamp.position, forward, up);
    }
    chosen.texel = 2 * slope / size;
}

bool LampShadows::changed(uint32_t layer, uint64_t contents) {
    const uint64_t all = std::max<uint64_t>(mix(contents, std::as_bytes(std::span(&matrices_[layer], 1))), 1);
    if (drawn_[layer] == all) return false;
    drawn_[layer] = all;
    return true;
}

} // namespace eng
