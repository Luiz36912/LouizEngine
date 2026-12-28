#include "check.h"

#include <engine/core/file.h>
#include <engine/save/save_store.h>

#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>

using namespace eng;
namespace fs = std::filesystem;

namespace {

const fs::path kFolder = "save_tests_files";
const std::string kKey = "0123456789abcdef";

template <class F>
bool refused(F&& action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void remembers() {
    fs::remove_all(kFolder);
    Json bag = Json::object();
    bag.set("espada", 1);
    bag.set("lugar", Json::parse("[1, 2.5, -3]"));
    {
        SaveStore saves(kFolder);
        CHECK(!saves.find("fase"));
        saves.set("fase", 3);
        saves.addPlayer(7, kKey);
        saves.set("mochila", bag, 7);
        saves.set("vida", 10, 7);
        saves.set("vida", {}, 7); // Null apaga
        CHECK(!saves.find("mochila") && !saves.find("vida", 7) && *saves.find("mochila", 7) == bag);
        CHECK(refused([&] { saves.set("x", 1, 8); }));
    }
    SaveStore saves(kFolder);
    CHECK(*saves.find("fase") == Json(3));
    saves.addPlayer(1, kKey); // outro número, a mesma pessoa
    saves.addPlayer(2, "outra");
    CHECK(*saves.find("mochila", 1) == bag && !saves.find("mochila", 2));
    saves.clear(1);
    saves.flush();
    CHECK(!saves.find("mochila", 1));
    CHECK(readTextFile(kFolder / "players" / (kKey + ".json")).find("espada") == std::string::npos);
    CHECK(refused([&] { saves.addPlayer(3, "../fora"); }));
}

// Quem volta logo depois de sair encontra o que deixou, mesmo antes de ir para o disco.
void comesBack() {
    fs::remove_all(kFolder);
    SaveStore saves(kFolder);
    double now = 0;
    for (int i = 1; i <= 50; ++i) {
        saves.addPlayer(5, kKey);
        CHECK(i == 1 || *saves.find("vez", 5) == Json(i - 1));
        saves.set("vez", i, 5);
        saves.removePlayer(5);
        saves.update(now += 0.1);
    }
    // Sem flush(): update() grava sozinho.
    const auto written = [&] {
        const fs::path file = kFolder / "players" / (kKey + ".json");
        return fs::exists(file) && readTextFile(file).find("50") != std::string::npos;
    };
    for (int i = 0; i < 200 && !written(); ++i) {
        saves.update(now += 6);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(written());
}

void survivesDamage() {
    const fs::path file = kFolder / "world.json";
    const auto writeTwice = [&] {
        fs::remove_all(kFolder);
        SaveStore saves(kFolder);
        saves.set("fase", 1);
        saves.flush();
        saves.set("fase", 2);
        saves.flush();
    };
    writeTwice();
    CHECK(fs::exists(kFolder / "world.json.bak") && !fs::exists(kFolder / "world.json.tmp"));
    for (const char* damage : {"", "{\"version\": 1, \"data\": {\"fa", "\x00\x01lixo", "{\"version\": 99, \"data\": {}}", "[]"}) {
        writeTwice();
        writeTextFile(file, damage);
        SaveStore saves(kFolder);
        CHECK(*saves.find("fase") == Json(1)); // a cópia anterior
        CHECK(fs::exists(kFolder / "world.json.broken"));
        saves.set("fase", 5);
        saves.flush();
        CHECK(SaveStore(kFolder).find("fase")->number() == 5);
    }
    writeTwice(); // queda entre as duas trocas de nome
    fs::remove(file);
    CHECK(SaveStore(kFolder).find("fase")->number() == 1);
    writeTwice(); // nada aproveitável: começa do zero, sem apagar o que havia
    writeTextFile(file, "x");
    writeTextFile(kFolder / "world.json.bak", "y");
    CHECK(!SaveStore(kFolder).find("fase") && readTextFile(kFolder / "world.json.broken") == "x");

    // Disco que recusa: avisa, guarda na memória e tenta de novo.
    fs::remove_all(kFolder);
    writeTextFile(kFolder, "um arquivo no lugar da pasta");
    SaveStore saves(kFolder);
    saves.set("fase", 9);
    saves.flush();
    fs::remove(kFolder);
    saves.flush();
    CHECK(SaveStore(kFolder).find("fase")->number() == 9);
}

void limits() {
    SaveStore saves; // só na memória
    const std::string big(3 << 20, 'a');
    saves.set("a", big);
    CHECK(refused([&] { saves.set("b", big); }));
    saves.set("a", {});
    saves.set("b", big);
    saves.addPlayer(1, "");
    saves.set("x", 1, 1);
    saves.removePlayer(1);
    saves.addPlayer(1, ""); // sem identificação: outra pessoa
    CHECK(!saves.find("x", 1));
    saves.addPlayer(2, kKey);
    saves.set("x", 1, 2);
    saves.removePlayer(2);
    saves.addPlayer(3, kKey); // a mesma, na mesma partida
    CHECK(saves.find("x", 3));
}

} // namespace

int main() {
    remembers();
    comesBack();
    survivesDamage();
    limits();
    fs::remove_all(kFolder);
    return testResult();
}
