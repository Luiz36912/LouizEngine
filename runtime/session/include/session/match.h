#pragma once
#include <string>

namespace eng {

// De que jeito se joga: sozinho, com a partida aberta para outros ou na partida de outra pessoa.
struct Match {
    enum class Kind { Solo, Host, Join };
    Kind kind = Kind::Solo;
    std::string address;    // só em Join; vazio = a primeira achada na rede local
    std::string password;   // em Host e Join; vazia = sem senha
    bool trustNew = false;  // só em Join: a pessoa aceitou que o servidor mudou
    std::string scene;      // em Solo e Host: onde começa, em scenes/; vazia = a de game.json
};

} // namespace eng
