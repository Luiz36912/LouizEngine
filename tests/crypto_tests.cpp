#include "check.h"

#include <engine/crypto/crypto.h>
#include <engine/crypto/handshake.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace eng;
using namespace eng::crypto;

namespace {

using Bytes = std::vector<std::byte>;
using Side = Handshake::Side;
using Result = Handshake::Result;

std::span<const std::byte> bytes(std::string_view text) { return std::as_bytes(std::span(text)); }
Key filled(int value) {
    Key key;
    key.fill(static_cast<std::byte>(value));
    return key;
}

// O mesmo aperto de mão calculado por outra implementação (OpenSSL), com chaves fixas.
void standard() {
    const KeyPair client = keyPairFrom(filled(1)), server = keyPairFrom(filled(2));
    Handshake a(Side::Client, client, filled(5), bytes("prologo"), keyPairFrom(filled(3)));
    Handshake b(Side::Server, server, filled(5), bytes("prologo"), keyPairFrom(filled(4)));
    const Bytes first = a.write();
    CHECK(toHex(first) == "5dfedd3b6bd47f6fa28ee15d969d5bb0ea53774d488bdaf9df1c6e0124b3ef22"
                          "75fa10ee1f092a31675c50f419441b15");
    CHECK(b.read(first) == Result::Ok);
    const Bytes second = b.write();
    CHECK(toHex(second) == "ac01b2209e86354fb853237b5de0f4fab13c7fcbf433a61c019369617fecf10b"
                           "ebf3157ec944af666a29aeefa2b9f3e3583e4e10f8c91f97760032427133e31c"
                           "cee1782ee51bf0bf825346a975d5899f8aa9d36d5f016b2d0cab63d75d94cf26");
    CHECK(a.read(second) == Result::Ok);
    const Bytes third = a.write();
    CHECK(toHex(third) == "eae022edf97cbe80818cb2cbe1d3b7e44a3c275535066ee631e34c42c0922d95"
                          "ca68e43f0ed6798ae77ceec3c5d720125acfdeb51a6bf98174c9059f31ee15cb");
    CHECK(b.read(third) == Result::Ok && a.finished() && b.finished());
    CHECK(a.peer() == server.shared && b.peer() == client.shared);

    const auto [toServer, fromServer] = a.ciphers();
    const auto [toClient, fromClient] = b.ciphers();
    Bytes sealed;
    toServer.seal(7, bytes("ctx"), bytes("oi"), sealed);
    CHECK(toHex(sealed) == "52a61467794a587f2791c28f85d86681e860");
    const auto opened = fromClient.open(7, bytes("ctx"), sealed);
    CHECK(opened && toHex(*opened) == toHex(bytes("oi")));
    CHECK(!fromClient.open(8, bytes("ctx"), sealed) && !fromClient.open(7, bytes("ctz"), sealed));
    CHECK(!fromServer.open(7, bytes("ctx"), sealed) && !fromClient.open(7, bytes("ctx"), std::span(sealed).first(15)));
    for (size_t i = 0; i < sealed.size() * 8; ++i) {
        Bytes changed = sealed;
        changed[i / 8] ^= std::byte{1} << (i % 8);
        CHECK(!fromClient.open(7, bytes("ctx"), changed));
    }
    sealed.clear();
    toClient.seal(uint64_t{1} << 40, {}, bytes("tchau"), sealed);
    CHECK(toHex(sealed) == "33021afb5cc8d82ae7db5c78d135816d0eb26ea38a" && fromServer.open(uint64_t{1} << 40, {}, sealed));
}

struct Pair {
    KeyPair client = makeKeyPair(), server = makeKeyPair();
    Handshake a, b;
    explicit Pair(const Key& clientPassword = {}, const Key& serverPassword = {}, std::string_view prologue = "p")
        : a(Side::Client, client, clientPassword, bytes("p")), b(Side::Server, server, serverPassword, bytes(prologue)) {}
};

void refusals() {
    Pair other({}, {}, "q");
    CHECK(other.b.read(other.a.write()) == Result::Invalid); // versões diferentes

    Pair pair(passwordKey("certa", "jogo"), passwordKey("errada", "jogo"));
    CHECK(pair.b.read(pair.a.write()) == Result::Ok && pair.a.read(pair.b.write()) == Result::Ok);
    CHECK(pair.b.read(pair.a.write()) == Result::WrongPassword && !pair.b.finished());

    // Qualquer bit trocado, em qualquer mensagem, impede a conexão.
    for (int message = 0; message < 3; ++message)
        for (size_t bit = 0; bit < 8 * 48; bit += 7) {
            Pair changed;
            bool ok = true;
            for (int i = 0; i < 3 && ok; ++i) {
                Handshake& from = i == 1 ? changed.b : changed.a;
                Handshake& to = i == 1 ? changed.a : changed.b;
                Bytes data = from.write();
                if (i == message) data[bit / 8 % data.size()] ^= std::byte{1} << (bit % 8);
                ok = to.read(data) == Result::Ok;
            }
            CHECK(!ok);
        }

    // Chaves degeneradas dariam um segredo conhecido.
    Pair weak;
    Bytes zero = weak.a.write();
    std::fill_n(zero.begin(), 32, std::byte{0});
    CHECK(weak.b.read(zero) == Result::Invalid);
    CHECK(throws<std::logic_error>([&] { static_cast<void>(weak.b.write()); }));
    CHECK(throws<std::logic_error>([&] { static_cast<void>(weak.a.ciphers()); }));
    CHECK(weak.a.read({}) == Result::Invalid);
}

// Um intermediário com identidade própria fala com os dois lados, mas não consegue ser o cliente.
void middleman() {
    const KeyPair client = makeKeyPair(), server = makeKeyPair(), evil = makeKeyPair();
    Handshake a(Side::Client, client, {}, {}), fakeServer(Side::Server, evil, {}, {});
    Handshake fakeClient(Side::Client, evil, {}, {}), b(Side::Server, server, {}, {});
    CHECK(fakeServer.read(a.write()) == Result::Ok && a.read(fakeServer.write()) == Result::Ok);
    CHECK(a.peer() == evil.shared); // o cliente vê que não é o servidor conhecido
    CHECK(b.read(fakeClient.write()) == Result::Ok && fakeClient.read(b.write()) == Result::Ok);
    CHECK(b.read(a.write()) == Result::Invalid); // a prova do cliente só vale na conexão dele
}

void tools() {
    CHECK(randomKey() != randomKey());
    const KeyPair pair = makeKeyPair();
    CHECK(keyFromHex(toHex(pair.secret)) == pair.secret && keyPairFrom(pair.secret).shared == pair.shared);
    CHECK(!keyFromHex("abc") && !keyFromHex(std::string(64, 'g')));
    CHECK(validFingerprint(fingerprint(pair.shared)) && fingerprint(pair.shared) != fingerprint(makeKeyPair().shared));
    CHECK(!validFingerprint("../../../../../../../../../../ab"));
    CHECK(passwordKey("", "a") == Key{} && passwordKey("x", "a") == passwordKey("x", "a"));
    CHECK(passwordKey("x", "a") != passwordKey("x", "b") && passwordKey("x", "a") != passwordKey("y", "a"));
    CHECK(equal(sign(pair.secret, bytes("a")), sign(pair.secret, bytes("a"))));
    CHECK(!equal(sign(pair.secret, bytes("a")), sign(pair.secret, bytes("b"))));
}

} // namespace

int main() {
    standard();
    refusals();
    middleman();
    tools();
    return testResult();
}
