if(WIN32)
    set(socket_library ws2_32)
endif()

engine_add_module(network
    SOURCES
        src/address.cpp
        src/client.cpp
        src/connection.cpp
        src/discovery.cpp
        src/loopback.cpp
        src/protocol.cpp
        src/server.cpp
        src/udp_socket.cpp
    DEPS Engine::core Engine::crypto
    PRIVATE_DEPS ${socket_library})
