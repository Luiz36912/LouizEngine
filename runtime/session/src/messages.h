#pragma once
#include "driving.h"

#include <engine/network/connection.h>

#include <cstdint>

namespace eng {

// Primeiro byte de cada mensagem entre ServerSession e ClientSession.
//   Welcome   servidor -> cliente, confiável: contentHash() do jogo (u64), número (u32) e nome (texto) da
//             cena. O número cresce a cada troca, quando a mensagem vai de novo a todos
//   Ready     cliente -> servidor, confiável: número da cena carregada (u32); se quer guardar o
//             progresso (u8). Só então o servidor envia o que acontece nela
//   Joined    servidor -> cliente, confiável: número de rede do personagem (u32), a cada cena
//   Input     cliente -> servidor: número do último comando (u32), PlayerView
//             (9 x f32), quantidade (u8) e os últimos comandos, do mais antigo ao mais
//             novo (2 x f32, u32 e se foi dado sentado (u8), cada)
//   Snapshot  servidor -> cliente: número da cena (u32), tick (u32), último comando atendido (u32),
//             Transform, velocidade e apoio do personagem depois dele; número de rede da plataforma em
//             que ele está (u32) e, se houver, o Transform em relação a ela; número de rede do veículo que
//             ele dirige (u32) e, se houver, o VehicleState; e um ReplicationServer::Update
//   Sound     servidor -> cliente: asset (texto), posição (3 x f32), volume (f32)
//   Gui       servidor -> cliente, confiável: se é o último pedaço (u8) e um pedaço do
//             JSON de GuiState::apply()
//   Part      servidor -> cliente, confiável: número da cena (u32), parte do mundo (u32), tick (u32), se é
//             para carregar ou tirar (u8) e se é para já (u8)
//   PartReady cliente -> servidor, confiável: número da cena (u32), parte (u32) e o tick da ordem de carregar (u32)
//   Click     cliente -> servidor, confiável: um GuiClick; os campos em JSON
enum class MessageType : uint8_t { Welcome = 1, Ready, Joined, Input, Snapshot, Sound, Gui, Click, Part, PartReady };

inline constexpr size_t kInputsPerMessage = 8; // repetidos, para cobrir perdas
inline constexpr size_t kSnapshotHeader = 1 + 4 + 4 + 4 + 40 + 13 + 4 + 40 + 4 + kMaxVehicleState;
inline constexpr size_t kMaxUpdateSize = net::kMaxMessageSize - kSnapshotHeader;
inline constexpr size_t kGuiPiece = net::kMaxMessageSize - 2;
inline constexpr size_t kMaxUpdatesPerSnapshot = 14; // ~500 KB/s por jogador, no máximo

} // namespace eng
