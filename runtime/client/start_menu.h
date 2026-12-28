#pragma once
#include <engine/network/client.h>
#include <engine/network/discovery.h>
#include <engine/platform/input.h>
#include <session/game.h>
#include <session/match.h>

#include <optional>
#include <string>
#include <utility>

namespace eng {

// Escolha entre jogar sozinho, abrir a partida ou entrar em outra. Aceita mouse, teclado e controle.
class StartMenu {
public:
    explicit StartMenu(const Game& game) : game_(game) {}

    // Entre Ui::begin() e Ui::end(). Devolve a escolha, quando houver.
    std::optional<Match> draw(const Input& input, net::Seconds now);
    bool quit() const { return quit_; }
    // Por que voltou para cá. retry: volta à tela de entrar, pronta para corrigir problem; com
    // WrongServer, oferece aceitar o servidor.
    using Problem = net::Client::Problem;
    void explain(std::string reason, const std::optional<Match>& retry = {}, Problem problem = Problem::Other);

private:
    enum class Page { Start, Host, Join };

    void open(Page page);
    std::optional<Match> starting(const Input& input);
    std::optional<Match> hosting();
    std::optional<Match> joining(net::Seconds now);

    const Game& game_;
    std::string problem_;
    std::string address_;
    std::string password_;
    std::optional<Match> changed_; // última tentativa, se o servidor não era o mesmo
    std::optional<net::DiscoveryClient> search_;
    std::optional<net::Seconds> searchStart_;
    Page page_ = Page::Start;
    bool focusPassword_ = false;
    bool focusFirst_ = true; // na primeira vez que a tela aparecer
    bool quit_ = false;
};

} // namespace eng
