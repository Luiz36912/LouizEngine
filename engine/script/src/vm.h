#pragma once
#include "luau.h"

#include <engine/core/string_id.h>
#include <engine/ecs/world.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eng::script {

// Um script em execução, com suas próprias variáveis globais.
struct Environment {
    Entity entity; // inválida no script da partida
    StringId asset;
    lua_State* state = nullptr;
    int reference = LUA_NOREF; // impede a coleta de state
    int errors = 0;
    bool stepFailed = false; // onStep deu erro e não é mais chamado
    uint32_t seen = 0;
};

// Traduz um arquivo para a máquina virtual. Lança std::runtime_error com nome e linha do erro.
std::string compile(const std::string& name, std::string_view source);

// A máquina virtual: carrega arquivos, executa com limites e cuida das esperas. Não
// conhece o mundo do jogo.
class Vm {
public:
    // Suspende o limite de memória enquanto a engine mexe em outra corrotina no meio de
    // um script: o erro precisa surgir na que está executando, e não na outra.
    class Unlimited {
    public:
        explicit Unlimited(Vm& vm) : vm_(vm), before_(std::exchange(vm.limited_, false)) {}
        ~Unlimited() { vm_.limited_ = before_; }
        Unlimited(const Unlimited&) = delete;
        Unlimited& operator=(const Unlimited&) = delete;

    private:
        Vm& vm_;
        bool before_;
    };

    // owner é devolvido por owner(state).
    Vm(std::filesystem::path folder, void* owner);
    ~Vm();
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

    static void* owner(lua_State* L) { return of(L).owner_; }
    static Vm& of(lua_State* L) { return *static_cast<Vm*>(lua_callbacks(L)->userdata); }

    lua_State* main() { return main_; }
    void seal(); // depois de registrar as funções comuns, que passam a ser só para leitura

    std::unique_ptr<Environment> open(Entity entity, StringId asset);
    void close(Environment& environment); // cancela também as esperas
    void load(Environment& environment);  // executa o arquivo

    // Lança um erro em L se scripts já estiverem chamando uns aos outros vezes demais: cada
    // chamada ocupa a pilha do programa, que é pequena.
    void checkNesting(lua_State* L) const;

    static bool handles(const Environment& environment, const char* handler);
    // Para chamar um tratador: begin(), empilhar argumentos no resultado e finish().
    lua_State* begin(Environment& environment, const char* handler);
    void finish(Environment& environment, lua_State* thread, int arguments);
    // onStep: sem corrotina, por ser o mais frequente; não pode esperar.
    void callStep(Environment& environment, float seconds);

    void advance(float seconds); // retoma quem terminou de esperar
    double time() const { return time_; }

    // Relê os arquivos que mudaram. true = há versão nova, e tudo deve recomeçar.
    bool refresh();
    void forgetModules();

private:
    struct Program {
        std::string bytecode;
        std::filesystem::file_time_type changed;
    };
    struct Waiting {
        double until = 0;
        uint64_t order = 0;
        Environment* environment = nullptr;
        lua_State* thread = nullptr;
        int reference = LUA_NOREF;
    };
    struct Running {
        Environment* environment = nullptr;
        lua_State* thread = nullptr;
    };

    static void* allocate(void* self, void* block, size_t oldSize, size_t newSize);
    static void interrupt(lua_State* L, int gc);
    static int print(lua_State* L);
    static int wait(lua_State* L);
    static int spawn(lua_State* L);
    static int require(lua_State* L);

    std::filesystem::path pathOf(const std::string& name) const;
    Program read(const std::string& name) const;
    void pushChunk(lua_State* L, const std::string& name); // deixa a função do arquivo na pilha
    void resume(Environment& environment, lua_State* thread, int reference, int arguments);
    void report(Environment& environment, lua_State* thread);
    void enter(); // a engine vai chamar um script
    void leave();

    std::filesystem::path folder_;
    void* owner_;
    lua_State* main_ = nullptr;
    size_t memory_ = 0;
    bool limited_ = false;   // executando código de script
    bool exhausted_ = false; // o limite de memória foi atingido
    std::unordered_map<std::string, Program> programs_;
    std::unordered_map<std::string, int> modules_; // resultado de require(), por referência
    std::vector<Waiting> waiting_;
    uint64_t nextOrder_ = 0;
    double time_ = 0;

    Running running_;
    int nesting_ = 0; // resume() dentro de resume()
    double requestedWait_ = -1; // de wait() para resume()
    uint32_t interrupts_ = 0;
    bool expired_ = false; // passou do tempo
    std::chrono::steady_clock::time_point started_;
    std::chrono::nanoseconds spent_{}; // o que a thread já tinha processado em started_
};

} // namespace eng::script
