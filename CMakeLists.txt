cmake_minimum_required(VERSION 3.28)
project(LouizEngine VERSION 0.21.0 LANGUAGES C CXX) # C só para bibliotecas externas

option(ENGINE_CLIENT "Compila janela, gráficos e client; OFF compila só o servidor" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # o jogo exportado não exige instalar nada
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(EngineModule)

enable_testing()

add_subdirectory(third_party)
if(ENGINE_CLIENT)
    include(EngineShaders)
    add_subdirectory(shaders)
endif()
add_subdirectory(engine)
add_subdirectory(runtime)
add_subdirectory(tests)
file(GLOB games CONFIGURE_DEPENDS games/*/CMakeLists.txt) # jogos com código próprio; a engine não depende deles
foreach(game IN LISTS games)
    cmake_path(GET game PARENT_PATH folder)
    add_subdirectory(${folder})
endforeach()
