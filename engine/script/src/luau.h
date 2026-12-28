#pragma once
// Único lugar que inclui a biblioteca Luau. Os erros dela são exceções C++, então
// destrutores funcionam normalmente dentro das funções chamadas por scripts.
#include <lua.h>
#include <lualib.h>
