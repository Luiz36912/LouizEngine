#pragma once
#include <engine/core/bytes.h>
#include <engine/physics/vehicle.h>
#include <session/game.h>

namespace eng {

// O que servidor e cliente fazem igual com quem dirige. Sentado, PlayerInput::x é para os lados e z, para a frente.
Pedals pedalsOf(const PlayerInput& input, uint32_t handbrake);

void write(ByteWriter& out, const VehicleState& state);
VehicleState readVehicle(ByteReader& in);
inline constexpr size_t kMaxVehicleState = 13 * 4 + 2 * 4 + 1 + kMaxWheels * 4;

// Gira, vira e assenta no chão as rodas de todos os veículos, conforme o lugar em que cada um aparece. Só aparência.
void poseWheels(World& world, const PhysicsWorld& physics, Vec3 viewer, float seconds);

} // namespace eng
