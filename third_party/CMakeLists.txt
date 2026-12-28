# Bibliotecas externas, com versão e hash fixos. Baixadas na primeira configuração.
include(FetchContent)

set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

# Jolt Physics (licença MIT): colisão e corpos rígidos.
set(CROSS_PLATFORM_DETERMINISTIC ON) # mesma conta no Windows e no Linux, para a previsão do cliente
set(OVERRIDE_CXX_FLAGS OFF)
set(ENABLE_ALL_WARNINGS OFF)
set(GENERATE_DEBUG_SYMBOLS OFF)
set(INTERPROCEDURAL_OPTIMIZATION OFF)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
set(CPP_EXCEPTIONS_ENABLED ON)
set(CPP_RTTI_ENABLED ON) # derivamos de classes da Jolt, e o GCC exige RTTI igual dos dois lados
set(USE_STATIC_MSVC_RUNTIME_LIBRARY ON CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF)
set(ENABLE_OBJECT_STREAM OFF)
set(ENABLE_INSTALL OFF)
set(JPH_USE_DX12 OFF)
set(JPH_USE_VK OFF)
set(JPH_USE_MTL OFF)
set(JPH_USE_CPU_COMPUTE OFF)
FetchContent_Declare(Jolt
    URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.7.0.tar.gz
    URL_HASH SHA256=9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc
    SOURCE_SUBDIR Build
    SYSTEM EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(Jolt)

# Luau (licença MIT): linguagem dos scripts, com compilação para código nativo.
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW) # respeita as opções abaixo
set(LUAU_BUILD_CLI OFF)
set(LUAU_BUILD_TESTS OFF)
FetchContent_Declare(Luau
    URL https://github.com/luau-lang/luau/archive/refs/tags/0.751.tar.gz
    URL_HASH SHA256=d3646b335c301c2a178ebf4569d4e850941a98ae0a48c53e23d60ce002302112
    SYSTEM EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(Luau)

# Monocypher (domínio público ou BSD): criptografia. Só o necessário é extraído, porque o pacote tem
# atalhos de documentação que o Windows não deixa criar.
set(monocypher_SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/monocypher-4.0.3")
if(NOT EXISTS "${monocypher_SOURCE_DIR}/LICENCE.md")
    set(package "${CMAKE_BINARY_DIR}/_deps/monocypher-4.0.3.tar.gz")
    file(DOWNLOAD https://github.com/LoupVaillant/Monocypher/releases/download/4.0.3/monocypher-4.0.3.tar.gz "${package}"
        EXPECTED_HASH SHA256=8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66 TLS_VERIFY ON)
    file(ARCHIVE_EXTRACT INPUT "${package}" DESTINATION "${CMAKE_BINARY_DIR}/_deps"
        PATTERNS "*/src/monocypher.c" "*/src/monocypher.h" "*/LICENCE.md")
endif()
add_library(monocypher STATIC EXCLUDE_FROM_ALL "${monocypher_SOURCE_DIR}/src/monocypher.c")
target_include_directories(monocypher SYSTEM PUBLIC "${monocypher_SOURCE_DIR}/src")

# Junta as licenças, que acompanham todo jogo exportado.
function(engine_write_licenses)
    set(text "Este programa usa a engine e as bibliotecas abaixo.\n")
    while(ARGN)
        list(POP_FRONT ARGN name file)
        file(READ "${file}" license)
        string(APPEND text "\n==== ${name} ====\n\n${license}\n")
    endwhile()
    file(CONFIGURE OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/licenses.txt" CONTENT "${text}" @ONLY)
endfunction()
set(licenses
    "Louiz Engine" "${CMAKE_SOURCE_DIR}/NOTICE"
    "Louiz Engine, Apache License 2.0" "${CMAKE_SOURCE_DIR}/LICENSE"
    "Jolt Physics" "${jolt_SOURCE_DIR}/LICENSE"
    "Luau" "${luau_SOURCE_DIR}/LICENSE.txt"
    "Lua" "${luau_SOURCE_DIR}/lua_LICENSE.txt"
    "Monocypher" "${monocypher_SOURCE_DIR}/LICENCE.md")
if(NOT ENGINE_CLIENT)
    engine_write_licenses(${licenses})
    return()
endif()

# SDL3 (licença zlib): janela, teclado, mouse e controles.
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
set(SDL_TESTS OFF)
set(SDL_EXAMPLES OFF)
set(SDL_INSTALL OFF)
set(SDL_GPU OFF)    # os gráficos são do nosso rhi
set(SDL_RENDER OFF)
set(SDL_CAMERA OFF)
FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
    URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
    SYSTEM EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(SDL3)

# miniaudio (domínio público ou MIT-0): saída de som, mistura e leitura de WAV, MP3 e FLAC.
FetchContent_Declare(miniaudio
    URL https://github.com/mackron/miniaudio/archive/refs/tags/0.11.26.tar.gz
    URL_HASH SHA256=838ba55a21c9142adf7b76bdc4351e5cd8b7ae128f46b25ec25f94ae9969c600
    SOURCE_SUBDIR none) # só baixa: o alvo abaixo compila o único arquivo necessário
FetchContent_MakeAvailable(miniaudio)
add_library(miniaudio STATIC EXCLUDE_FROM_ALL "${miniaudio_SOURCE_DIR}/miniaudio.c")
target_include_directories(miniaudio SYSTEM PUBLIC "${miniaudio_SOURCE_DIR}")
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION MA_NO_RESOURCE_MANAGER)
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# Dear ImGui (licença MIT): interface do editor. A fonte Roboto vem junto (licença Apache 2.0).
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1-docking.tar.gz
    URL_HASH SHA256=055a0b9023905e7ad9c0852706a7b19ca4cc8a34e56f4b25732edb9d8efda961
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(imgui)
add_library(imgui STATIC EXCLUDE_FROM_ALL
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp")
target_include_directories(imgui SYSTEM PUBLIC
    "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends" "${imgui_SOURCE_DIR}/misc/cpp")
target_compile_definitions(imgui PUBLIC "ImDrawIdx=unsigned int" IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEFAULT_FONT)
target_link_libraries(imgui PRIVATE SDL3::SDL3-static)
set(ENGINE_UI_FONT "${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf" PARENT_SCOPE)
engine_write_licenses(${licenses}
    "SDL" "${sdl3_SOURCE_DIR}/LICENSE.txt"
    "miniaudio" "${miniaudio_SOURCE_DIR}/LICENSE"
    "Dear ImGui" "${imgui_SOURCE_DIR}/LICENSE.txt"
    "Roboto (fonte), Apache License 2.0" "${CMAKE_CURRENT_SOURCE_DIR}/apache-2.0.txt")
