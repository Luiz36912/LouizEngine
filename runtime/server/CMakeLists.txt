# Sem janela nem gráficos: deve compilar e rodar em máquina sem GPU.
add_executable(server main.cpp $<$<BOOL:${WIN32}>:${CMAKE_SOURCE_DIR}/cmake/utf8.manifest>)
target_link_libraries(server PRIVATE Engine::session)
engine_target_defaults(server)
