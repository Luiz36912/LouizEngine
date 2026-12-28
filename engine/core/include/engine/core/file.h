#pragma once
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Lançam std::runtime_error se o arquivo não puder ser lido ou gravado.
std::vector<std::byte> readFile(const std::filesystem::path& path);
std::string readTextFile(const std::filesystem::path& path);
void writeTextFile(const std::filesystem::path& path, std::string_view text);

// Texto UTF-8, para mensagens; e o caminho a partir de texto UTF-8.
std::string toUtf8(const std::filesystem::path& path);
std::filesystem::path fromUtf8(std::string_view text);

// Arquivos da pasta e das de dentro dela com esta extensão (".json"; vazia = todos): caminhos a partir de folder,
// com "/", em ordem. Lista vazia se a pasta não existir.
std::vector<std::string> filesIn(const std::filesystem::path& folder, std::string_view extension = {});

// Resolve um nome vindo de cena ou rede dentro de root. Lança std::runtime_error
// se ele tentar sair da pasta (caminho absoluto ou "..").
std::filesystem::path resolveInside(const std::filesystem::path& root, std::string_view name);

} // namespace eng
