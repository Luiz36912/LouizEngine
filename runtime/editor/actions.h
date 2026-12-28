#pragma once
#include "workspace.h"

#include <string>

namespace eng {

// Criações do menu e arquivos soltos na cena, comuns a vários painéis. Todas valem no fim
// do quadro e selecionam o resultado.

inline constexpr const char* kFilePayload = "ARQUIVO"; // arrastar e soltar: caminho a partir da pasta do jogo

void createMenu(Workspace& workspace, ObjectId parent, Vec3 position); // itens de menu; position no mundo
void deleteSelection(Workspace& workspace);
void duplicateSelection(Workspace& workspace);

// Itens de menu para um objeto da cena: tornar reutilizável ou, se for uma cópia, abrir o original e separar.
void reuseMenu(Workspace& workspace, ObjectId object);
void openPart(Workspace& workspace, ObjectId object); // abre a cena dela, se for uma parte do mundo

// Modelo ou objeto reutilizável: cria um objeto em position. Imagem, som ou script: muda target, se houver.
// flat: solto na vista 2D, onde uma imagem vira um objeto.
void useFile(Workspace& workspace, const std::string& file, ObjectId target, Vec3 position, bool flat = false);

} // namespace eng
