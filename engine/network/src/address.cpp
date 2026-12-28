#include <engine/network/address.h>

#include "sockets.h"

#include <charconv>
#include <format>
#include <memory>
#include <stdexcept>
#include <system_error>

namespace eng::net {

std::string Address::text() const {
    return std::format("{}.{}.{}.{}:{}", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, port);
}

bool isLocalNetwork(uint32_t ip) {
    return ip >> 24 == 127 || ip >> 24 == 10 || ip >> 20 == (172 << 4 | 1) || ip >> 16 == (192 << 8 | 168) ||
           ip >> 16 == (169 << 8 | 254);
}

Address resolve(const std::string& text, uint16_t defaultPort) {
    Address address{0, defaultPort};
    std::string host = text;
    if (const size_t colon = text.rfind(':'); colon != std::string::npos) {
        host = text.substr(0, colon);
        const char* end = text.data() + text.size();
        const auto [stop, error] = std::from_chars(text.data() + colon + 1, end, address.port);
        if (error != std::errc{} || stop != end || address.port == 0)
            throw std::runtime_error("porta inválida em " + text);
    }

    startSockets();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* list = nullptr;
    if (host.empty() || getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0 || !list)
        throw std::runtime_error("endereço não encontrado: " + text);
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owner(list, freeaddrinfo);
    address.ip = ntohl(reinterpret_cast<const sockaddr_in*>(list->ai_addr)->sin_addr.s_addr);
    return address;
}

} // namespace eng::net
