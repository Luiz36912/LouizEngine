#pragma once
// Únicas diferenças de sockets entre Windows e Linux. Não inclua fora deste módulo.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>

#include <mswsock.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace eng::net {

void startSockets(); // chamável várias vezes; lança std::runtime_error

} // namespace eng::net
