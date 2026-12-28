#pragma once
#include <engine/core/json.h>
#include <engine/gui/screen.h>

#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace eng {

// O que uma pessoa vê: os valores usados nas telas e quais estão abertas.
struct GuiState {
    std::map<std::string, Json, std::less<>> values;
    std::map<std::string, bool, std::less<>> screens; // ausente = GuiScreen::open
    std::map<std::string, Json, std::less<>> local;   // deste computador, com nomes que começam com "@"

    bool shown(const GuiScreen& screen) const;
    // {"values": {...}, "screens": {...}}; null apaga. Lança se o formato não for este.
    void apply(const Json& changes);
};

// Onde os nomes de um GuiTemplate são procurados: no item da lista e depois em volta dele.
struct GuiScope {
    const GuiState* state = nullptr;
    const Json* item = nullptr;
    Json index; // "{index}": posição do item, a partir de 1
    const GuiScope* outer = nullptr;

    const Json* find(std::string_view name) const; // nullptr se não houver
};

} // namespace eng
