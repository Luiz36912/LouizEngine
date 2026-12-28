#pragma once
#include <engine/gui/library.h>
#include <engine/gui/state.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>

namespace eng {

inline constexpr size_t kMaxGuiData = 64 * 1024; // bytes de um valor binário

// O que o servidor mostra a cada pessoa. O que vale para todos inclui quem entrar depois;
// o que é de uma pessoa tem preferência para ela. player é um número único por pessoa.
class GuiStore {
public:
    using Player = std::optional<uint32_t>; // vazio = todos

    // library deve viver mais que este objeto.
    explicit GuiStore(const GuiLibrary& library) : library_(library) {}

    void addPlayer(uint32_t player);
    void removePlayer(uint32_t player);

    // Lançam std::runtime_error se o valor for grande demais ou a tela não existir.
    void set(const std::string& name, Json value, Player player = {}); // Null apaga
    void setData(const std::string& name, std::span<const std::byte> data, Player player = {}); // como GuiElement::quads: vira texto em base 64
    void show(const std::string& screen, bool shown, Player player = {});
    bool shown(const std::string& screen, Player player = {}) const;

    // O que mudou para a pessoa desde a última chamada, para GuiState::apply(). Null = nada.
    Json takeChanges(uint32_t player);
    GuiState view(uint32_t player) const;

private:
    struct Personal {
        GuiState state;
        std::set<std::string> values; // nomes que mudaram
        std::set<std::string> screens;
    };
    const GuiScreen& screen(const std::string& name) const;
    Personal& personal(uint32_t player);
    void store(const std::string& name, Json value, Player player);

    const GuiLibrary& library_;
    GuiState shared_;
    std::map<uint32_t, Personal> players_;
};

} // namespace eng
