#pragma once
#include "names.h"
#include "vm.h"

#include <engine/ecs/world.h>
#include <engine/physics/physics_world.h>
#include <engine/scene/objects.h>
#include <engine/scene/registry.h>
#include <engine/scene_navigation/walkers.h>
#include <engine/script/scripts.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace eng::script {

// O que as funções chamadas pelos scripts alcançam. É o owner da Vm.
struct Context {
    World& world;
    const Registry& registry;
    PhysicsWorld& physics;
    GuiStore* gui; // podem faltar
    SaveStore* saves;
    Walkers* walkers;
    Seats* seats;
    Names names;
    const ObjectLibrary* objects; // pode faltar
    std::set<std::string> scenes;
    TerrainSource terrains; // podem faltar
    TilesSource tiles;
    RigSource rigs;
    bool online;
    std::filesystem::path assets; // vazio = não há
    std::vector<std::string> actions;
    std::string scene;                       // a atual
    std::optional<std::string> sceneRequest; // de world.loadScene()
    std::vector<ScriptSound> sounds;
    std::vector<ScriptBreak> breaks;
    std::vector<Entity> replaced; // receberam outro componente Script
    // Chama uma função do script de target com os valores de from a partir do índice first.
    std::function<void(Entity target, const char* handler, lua_State* from, int first)> send;
};

// Cria "world" e o comportamento das entidades. Antes de Vm::seal().
void registerApi(Vm& vm);

} // namespace eng::script
