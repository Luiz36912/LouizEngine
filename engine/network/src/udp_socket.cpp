#include <engine/network/udp_socket.h>

#include "sockets.h"

#include <format>
#include <memory>
#include <stdexcept>

namespace eng::net {
namespace {

#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
constexpr Handle kInvalid = INVALID_SOCKET;
constexpr int kInUse = WSAEADDRINUSE;
int lastError() { return WSAGetLastError(); }
void closeHandle(Handle handle) { closesocket(handle); }
bool makeNonBlocking(Handle handle) {
    u_long enabled = 1;
    return ioctlsocket(handle, FIONBIO, &enabled) == 0;
}
#else
using Handle = int;
using Length = socklen_t;
constexpr Handle kInvalid = -1;
constexpr int kInUse = EADDRINUSE;
int lastError() { return errno; }
void closeHandle(Handle handle) { close(handle); }
bool makeNonBlocking(Handle handle) { return fcntl(handle, F_SETFL, fcntl(handle, F_GETFL, 0) | O_NONBLOCK) == 0; }
#endif

sockaddr_in toNative(const Address& address) {
    sockaddr_in native{};
    native.sin_family = AF_INET;
    native.sin_port = htons(address.port);
    native.sin_addr.s_addr = htonl(address.ip);
    return native;
}

bool setOption(Handle handle, int option, int value) {
    return setsockopt(handle, SOL_SOCKET, option, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
}

} // namespace

void startSockets() {
#ifdef _WIN32
    static const int result = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    if (result != 0) throw std::runtime_error(std::format("WSAStartup falhou ({})", result));
#endif
}

uint32_t localIp() {
    startSockets();
    // O endereço com que o sistema sairia para a internet. Em UDP, connect só escolhe o caminho: nada é enviado.
    const Handle handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == kInvalid) return 0;
    const sockaddr_in outside = toNative({192u << 24 | 2 << 8 | 1, 9}); // 192.0.2.1: reservado para exemplos, não é de ninguém
    sockaddr_in own{};
    Length length = sizeof(own);
    const bool found = connect(handle, reinterpret_cast<const sockaddr*>(&outside), sizeof(outside)) == 0 &&
                       getsockname(handle, reinterpret_cast<sockaddr*>(&own), &length) == 0;
    closeHandle(handle);
    if (found) return ntohl(own.sin_addr.s_addr);
    // Em uma rede sem saída, o que o próprio computador diz ter.
    char name[256]{};
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* list = nullptr;
    if (gethostname(name, sizeof(name) - 1) != 0 || getaddrinfo(name, nullptr, &hints, &list) != 0) return 0;
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owner(list, freeaddrinfo);
    for (const addrinfo* one = list; one; one = one->ai_next) {
        const uint32_t ip = ntohl(reinterpret_cast<const sockaddr_in*>(one->ai_addr)->sin_addr.s_addr);
        if (isLocalNetwork(ip) && ip >> 24 != 127) return ip;
    }
    return 0;
}

UdpSocket::UdpSocket(const Address& bindTo, SocketMode mode) {
    startSockets();
    const Handle handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == kInvalid) throw std::runtime_error(std::format("socket falhou (erro {})", lastError()));
    const auto fail = [&](const char* call) {
        const int error = lastError();
        closeHandle(handle);
        if (error == kInUse) throw std::runtime_error(std::format("a porta {} deste computador já está em uso por outra partida", bindTo.port));
        throw std::runtime_error(std::format("{} falhou em {} (erro {})", call, bindTo.text(), error));
    };

    if (!makeNonBlocking(handle)) fail("modo não bloqueante");
    if (mode == SocketMode::Shared) {
        if (!setOption(handle, SO_REUSEADDR, 1)) fail("SO_REUSEADDR");
        if (!setOption(handle, SO_BROADCAST, 1)) fail("SO_BROADCAST");
    }
    // Folga para rajadas; se o sistema recusar, segue com o padrão.
    setOption(handle, SO_RCVBUF, 1 << 20);
    setOption(handle, SO_SNDBUF, 1 << 20);
#ifdef _WIN32
    // Sem isto, enviar a quem já saiu faz o próximo recebimento falhar.
    BOOL report = FALSE;
    DWORD ignored = 0;
    WSAIoctl(handle, SIO_UDP_CONNRESET, &report, sizeof(report), nullptr, 0, &ignored, nullptr, nullptr);
#endif

    const sockaddr_in local = toNative(bindTo);
    if (bind(handle, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) fail("bind");
    sockaddr_in actual{};
    Length length = sizeof(actual);
    if (getsockname(handle, reinterpret_cast<sockaddr*>(&actual), &length) != 0) fail("getsockname");
    port_ = ntohs(actual.sin_port);
    handle_ = static_cast<intptr_t>(handle);
}

UdpSocket::~UdpSocket() { closeHandle(static_cast<Handle>(handle_)); }

void UdpSocket::send(const Address& to, std::span<const std::byte> packet) {
    // Falha de envio equivale a pacote perdido, que as camadas acima já tratam.
    const sockaddr_in target = toNative(to);
    static_cast<void>(sendto(static_cast<Handle>(handle_), reinterpret_cast<const char*>(packet.data()),
                             static_cast<Length>(packet.size()), 0, reinterpret_cast<const sockaddr*>(&target),
                             sizeof(target)));
}

std::optional<size_t> UdpSocket::receive(Address& from, std::span<std::byte> buffer) {
    sockaddr_in source{};
    Length length = sizeof(source);
    const auto received = recvfrom(static_cast<Handle>(handle_), reinterpret_cast<char*>(buffer.data()),
                                   static_cast<Length>(buffer.size()), 0, reinterpret_cast<sockaddr*>(&source), &length);
#ifdef _WIN32
    if (received < 0 && lastError() == WSAEMSGSIZE) return 0; // grande demais: no Linux ele só chega cortado
#endif
    if (received < 0) return std::nullopt;
    from = {ntohl(source.sin_addr.s_addr), ntohs(source.sin_port)};
    return static_cast<size_t>(received);
}

} // namespace eng::net
