#pragma once
#include <engine/crypto/crypto.h>
#include <engine/network/address.h>

#include <filesystem>
#include <string>
#include <utility>

namespace eng {

// Lê a identidade guardada em file, ou cria uma na primeira vez. É um segredo: quem tiver o
// arquivo entra no lugar da pessoa, ou se passa pelo servidor.
crypto::KeyPair loadKey(const std::filesystem::path& file);

// Um lugar para entrar, escrito como "jogo.com:27600" ou "jogo.com:27600#código do servidor".
struct ServerPlace {
    net::Address address;
    std::string name;     // como foi escrito, sempre com a porta e sem o código
    std::string expected; // código que o servidor precisa ter; vazio = qualquer um
    bool pinned = false;  // expected veio escrito, e não de KnownServers
};

// Servidores em que a pessoa já entrou. Na internet, da segunda vez em diante o servidor precisa
// ser o mesmo. Na rede de casa os endereços mudam de dono, então lá não há conferência.
class KnownServers {
public:
    explicit KnownServers(std::filesystem::path file) : file_(std::move(file)) {} // vazio = não guarda

    // Consulta o nome e o que se sabe dele. Lança std::runtime_error.
    ServerPlace find(const std::string& text) const;
    void remember(const ServerPlace& place, const std::string& fingerprint) const; // depois de entrar
    void forget(const ServerPlace& place) const; // a pessoa aceitou que o servidor mudou

private:
    std::filesystem::path file_;
};

} // namespace eng
