#pragma once
#include <engine/assets/rig.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>
#include <utility>

namespace eng {

// Esqueleto e animações de um modelo; nullptr se ele não os tiver.
using RigSource = std::function<const Rig*(StringId asset)>;

// Os de um jogo, para quem não desenha nada, como o servidor. Cada arquivo é lido na primeira vez em que alguém o pede.
class RigLibrary {
public:
    explicit RigLibrary(std::filesystem::path assets) : assets_(std::move(assets)) {}

    // Lança std::runtime_error se o arquivo não existir ou for inválido. O endereço vale enquanto a biblioteca existir.
    const Rig* find(StringId asset);

private:
    std::filesystem::path assets_;
    std::unordered_map<uint32_t, std::optional<Rig>> rigs_; // por StringId::value()
};

} // namespace eng
