find_program(SLANGC_EXECUTABLE slangc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

# Compila shaders .slang para SPIR-V em <build>/bin/shaders, com todos os entry
# points marcados com [shader(...)]. Código comum fica em arquivos .slangh.
# Avisos desligados: a mesma tabela de texturas declarada com dois tipos (39001) e recursos
# básicos do SPIR-V acrescentados ao perfil (41012).
function(engine_add_shaders target)
    file(GLOB headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.slangh")
    set(outputs)
    foreach(source IN LISTS ARGN)
        get_filename_component(name "${source}" NAME_WE)
        set(input "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        set(output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders/${name}.spv")
        add_custom_command(
            OUTPUT "${output}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders"
            COMMAND "${SLANGC_EXECUTABLE}" "${input}"
                    -target spirv -profile spirv_1_5 -fvk-use-entrypoint-name
                    -matrix-layout-column-major -warnings-disable 39001,41012 -O2 -o "${output}"
            DEPENDS "${input}" ${headers}
            COMMENT "Shader ${source}"
            VERBATIM)
        list(APPEND outputs "${output}")
    endforeach()
    add_custom_target(${target} DEPENDS ${outputs})
endfunction()
