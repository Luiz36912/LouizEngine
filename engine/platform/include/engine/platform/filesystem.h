#pragma once
#include <filesystem>
#include <string>

namespace eng {

std::filesystem::path executableDir();

// Pasta desta pessoa para um programa, criada se faltar: %APPDATA%\name ou ~/.local/share/name.
std::filesystem::path userDataDir(const std::string& name);

// O idioma que a pessoa escolheu no sistema, em letras minúsculas: "pt". Vazio se não der para saber.
std::string systemLanguage();

// Abre no programa padrão do sistema. Lança std::runtime_error se não conseguir.
void openExternally(const std::filesystem::path& file);

} // namespace eng
