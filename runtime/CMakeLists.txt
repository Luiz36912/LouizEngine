add_subdirectory(session)
add_subdirectory(server)
if(ENGINE_CLIENT)
    add_subdirectory(play)
    add_subdirectory(client)
    add_subdirectory(exporter)
    add_subdirectory(editor)
endif()

# Copia os jogos para junto dos executáveis, só o que mudou, e tira de lá o que saiu do projeto.
add_custom_target(games ALL
    COMMAND "${CMAKE_COMMAND}" "-DFROM=${CMAKE_SOURCE_DIR}/games" "-DOUT=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/games"
            -P "${CMAKE_SOURCE_DIR}/cmake/CopyGames.cmake"
    COMMENT "Copiando jogos"
    VERBATIM)
