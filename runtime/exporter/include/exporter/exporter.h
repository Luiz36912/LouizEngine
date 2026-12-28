#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace eng {

struct ExportOptions {
    std::filesystem::path game;     // pasta com game.json
    std::filesystem::path output;   // onde criar a pasta com o nome do jogo
    std::filesystem::path programs; // onde está o client compilado; vazia = releasePrograms()
    bool server = false;            // inclui o servidor dedicado
};

struct ExportResult {
    std::filesystem::path folder;
    std::filesystem::path program; // o que a pessoa abre
    size_t files = 0;
    uint64_t bytes = 0;
    std::vector<std::string> warnings;
};

// O que impediria o jogo de funcionar, e o que só merece atenção.
struct GameProblems {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
};
GameProblems checkGame(const std::filesystem::path& root);

// Os programas otimizados desta engine. Lança std::runtime_error se não foram compilados.
std::filesystem::path releasePrograms();

// Confere o jogo e monta a pasta. Exportar de novo no mesmo lugar troca só o que é do jogo: o
// que mais houver nela fica, como o progresso de um servidor. Lança std::runtime_error se o jogo
// tiver erros ou se a pasta já existir com outra coisa dentro.
ExportResult exportGame(const ExportOptions& options);

// Põe o programa na pasta do jogo, para abrir sem exportar; o jogo pode estar nela ou em "game", dentro dela.
// Devolve o que a pessoa abre.
std::filesystem::path addProgram(const std::filesystem::path& folder, std::vector<std::string>& warnings);

} // namespace eng
