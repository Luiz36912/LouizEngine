# Opções de compilação comuns a todo o projeto.
function(engine_target_defaults target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /Zc:preprocessor)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -Wno-missing-field-initializers)
    endif()
    if(WIN32)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
    endif()
endfunction()

# Declara um módulo da engine como biblioteca estática Engine::<nome>.
#   engine_add_module(nome SOURCES ... [DEPS ...] [PRIVATE_DEPS ...])
# DEPS:         dependências expostas nos headers públicos.
# PRIVATE_DEPS: dependências usadas só em src/.
function(engine_add_module name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS;PRIVATE_DEPS" ${ARGN})
    set(target engine_${name})
    add_library(${target} STATIC ${ARG_SOURCES})
    add_library(Engine::${name} ALIAS ${target})
    target_include_directories(${target}
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(${target} PUBLIC ${ARG_DEPS} PRIVATE ${ARG_PRIVATE_DEPS})
    engine_target_defaults(${target})
endfunction()
