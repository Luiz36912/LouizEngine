#pragma once
#include <engine/core/json.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Objetos reutilizáveis: a pasta objects/ de um jogo. Cada arquivo é uma cena com uma única entidade na
// raiz, o original. Em uma cena, ou dentro de outro original, uma cópia é
//   {"object": "door.json", "components": {...}}
// só com o que ela tem de diferente; um componente null não vem do original. O que está dentro do
// original é igual em todas as cópias.
class ObjectLibrary {
public:
    ObjectLibrary() = default;
    // Lê a pasta, que pode não existir. Lança std::runtime_error se algum arquivo for inválido.
    explicit ObjectLibrary(const std::filesystem::path& folder);

    // Inclui ou troca um original. Lança std::runtime_error e fica como estava se o texto for inválido, usar
    // um original que não existe ou contiver ele mesmo.
    void set(const std::string& name, std::string_view text);
    bool contains(const std::string& name) const { return originals_.contains(name); }
    std::vector<std::string> names() const;
    uint64_t hash() const; // do conteúdo; igual com quebras de linha Windows ou Linux

    // A entidade como em um arquivo de cena, com o conteúdo dos originais no lugar das cópias, em todos os níveis.
    Json expand(const Json& entity) const { return expand(entity, 0); }
    Json original(const std::string& name) const; // o mesmo, de uma cópia sem mudanças

private:
    struct Original {
        Json entity;
        uint64_t hash = 0;
    };

    static Original read(std::string_view text);
    Json expand(const Json& entity, int depth) const;

    std::map<std::string, Original> originals_;
};

} // namespace eng
