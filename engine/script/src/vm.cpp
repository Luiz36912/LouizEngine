#include "vm.h"

#include "values.h"

#include <engine/core/cpu_time.h>
#include <engine/core/file.h>
#include <engine/core/log.h>

#include <Luau/CodeGen.h>
#include <Luau/CodeGenOptions.h>
#include <Luau/Common.h>
#include <Luau/Compiler.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace eng::script {
namespace {

constexpr size_t kMaxMemory = size_t{256} << 20;
constexpr auto kMaxTime = std::chrono::seconds(1); // de processamento, em uma chamada da engine a um script
constexpr uint32_t kInterruptsPerCheck = 256;      // consultar o relógio a cada volta de laço seria caro
constexpr int kMaxReports = 20;
constexpr int kMaxNesting = 30;
constexpr int kLoading = -2; // em modules_

// Sem isto o compilador leria entity.position uma vez só, ao carregar o arquivo.
constexpr const char* kMutable[]{"entity", nullptr};

} // namespace

std::string compile(const std::string& name, std::string_view source) {
    Luau::CompileOptions options;
    options.optimizationLevel = 2;
    options.mutableGlobals = kMutable;
    std::string bytecode = Luau::compile(std::string(source), options);
    if (bytecode.empty() || bytecode[0] == 0) // versão 0: o resto é ":linha: mensagem"
        throw std::runtime_error(name + (bytecode.empty() ? ": vazio" : bytecode.substr(1)));
    return bytecode;
}

Vm::Vm(std::filesystem::path folder, void* owner) : folder_(std::move(folder)), owner_(owner) {
    Luau::assertHandler() = [](const char* expression, const char* file, int line, const char*) {
        log::error("Luau {}:{}: {}", file, line, expression);
        return 1; // interrompe no depurador
    };
    main_ = lua_newstate(&Vm::allocate, this);
    if (!main_) throw std::runtime_error("sem memória para os scripts");
    lua_callbacks(main_)->userdata = this;
    lua_callbacks(main_)->interrupt = &Vm::interrupt;
    if (Luau::CodeGen::isSupported()) Luau::CodeGen::create(main_);
    luaL_openlibs(main_);
    lua_pushcfunction(main_, &Vm::print, "print");
    lua_setglobal(main_, "print");
    lua_pushcfunction(main_, &Vm::wait, "wait");
    lua_setglobal(main_, "wait");
    lua_pushcfunction(main_, &Vm::spawn, "spawn");
    lua_setglobal(main_, "spawn");
    lua_pushcfunction(main_, &Vm::require, "require");
    lua_setglobal(main_, "require");
}

Vm::~Vm() { lua_close(main_); }

void Vm::seal() { luaL_sandbox(main_); }

// O limite só vale enquanto um script executa: aí o erro é dele e não da engine.
void* Vm::allocate(void* self, void* block, size_t oldSize, size_t newSize) {
    Vm& vm = *static_cast<Vm*>(self);
    if (newSize == 0) {
        std::free(block);
        vm.memory_ -= oldSize;
        return nullptr;
    }
    if (vm.limited_ && newSize > oldSize && vm.memory_ + newSize - oldSize > kMaxMemory) {
        vm.exhausted_ = true;
        return nullptr;
    }
    void* result = std::realloc(block, newSize);
    if (result) vm.memory_ += newSize - oldSize;
    return result;
}

void Vm::enter() {
    interrupts_ = 0;
    expired_ = false;
    started_ = std::chrono::steady_clock::now();
    spent_ = threadCpuTime();
}

void Vm::leave() { // o que o culpado deixou não pode faltar aos outros
    if (std::exchange(exhausted_, false)) lua_gc(main_, LUA_GCCOLLECT, 0);
}

void Vm::interrupt(lua_State* L, int gc) {
    if (gc >= 0) return;
    Vm& vm = of(L);
    if (!vm.expired_ && ++vm.interrupts_ % kInterruptsPerCheck == 0)
        vm.expired_ = std::chrono::steady_clock::now() - vm.started_ > kMaxTime // consulta barata, que quase sempre basta
            && threadCpuTime() - vm.spent_ > kMaxTime; // com o computador ocupado por outros programas, o relógio anda e o script não
    if (vm.expired_) // em todo ponto de parada, para um pcall dentro de um laço não escapar
        luaL_error(L, "o script passou do limite de 1 segundo sem devolver o controle (falta um wait?)");
}

// ---- arquivos

std::filesystem::path Vm::pathOf(const std::string& name) const { return resolveInside(folder_, name); }

Vm::Program Vm::read(const std::string& name) const {
    const std::filesystem::path path = pathOf(name);
    Program program;
    std::error_code missing; // se faltar, readTextFile() explica melhor
    program.changed = std::filesystem::last_write_time(path, missing);
    program.bytecode = compile(name, readTextFile(path));
    return program;
}

void Vm::pushChunk(lua_State* L, const std::string& name) {
    auto found = programs_.find(name);
    if (found == programs_.end()) found = programs_.emplace(name, read(name)).first;
    const std::string& bytecode = found->second.bytecode;
    if (luau_load(L, ("=" + name).c_str(), bytecode.data(), bytecode.size(), 0) != 0) {
        const std::string message = lua_tostring(L, -1);
        lua_pop(L, 1);
        throw std::runtime_error(message);
    }
    if (Luau::CodeGen::isSupported()) Luau::CodeGen::compile(L, -1, Luau::CodeGen::CodeGen_OnlyNativeModules);
}

bool Vm::refresh() {
    std::vector<std::pair<Program*, Program>> changed;
    bool valid = true;
    for (auto& [name, program] : programs_) {
        std::error_code error;
        const auto time = std::filesystem::last_write_time(pathOf(name), error);
        if (error || time == program.changed) continue; // pode estar sendo salvo agora
        program.changed = time;
        try {
            changed.emplace_back(&program, read(name));
        } catch (const std::runtime_error& failure) {
            log::error("Script não recarregado: {}", failure.what());
            valid = false;
        }
    }
    if (!valid) // tenta de novo quando o arquivo com erro mudar
        for (auto& [program, fresh] : changed) program->changed = {};
    if (!valid || changed.empty()) return false;
    for (auto& [program, fresh] : changed) *program = std::move(fresh);
    return true;
}

void Vm::forgetModules() {
    for (const auto& [name, reference] : modules_)
        if (reference >= 0) lua_unref(main_, reference);
    modules_.clear();
}

// ---- execução

std::unique_ptr<Environment> Vm::open(Entity entity, StringId asset) {
    auto environment = std::make_unique<Environment>();
    environment->entity = entity;
    environment->asset = asset;
    environment->state = lua_newthread(main_);
    environment->reference = lua_ref(main_, -1);
    lua_pop(main_, 1);
    luaL_sandboxthread(environment->state);
    return environment;
}

void Vm::close(Environment& environment) {
    std::erase_if(waiting_, [&](const Waiting& entry) {
        if (entry.environment != &environment) return false;
        lua_unref(main_, entry.reference);
        return true;
    });
    lua_unref(main_, environment.reference);
    environment.state = nullptr;
}

void Vm::load(Environment& environment) {
    lua_State* thread = lua_newthread(environment.state); // herda as globais
    const int reference = lua_ref(environment.state, -1);
    lua_pop(environment.state, 1);
    try {
        pushChunk(thread, environment.asset.text());
    } catch (const std::exception& error) {
        log::error("Script: {}", error.what());
        lua_unref(main_, reference);
        return;
    }
    resume(environment, thread, reference, 0);
}

bool Vm::handles(const Environment& environment, const char* handler) {
    lua_checkstack(environment.state, 1);
    const bool found = lua_rawgetfield(environment.state, LUA_GLOBALSINDEX, handler) == LUA_TFUNCTION;
    lua_pop(environment.state, 1);
    return found;
}

lua_State* Vm::begin(Environment& environment, const char* handler) {
    lua_checkstack(environment.state, 1);
    lua_State* thread = lua_newthread(environment.state); // finish() o tira da pilha
    lua_rawgetfield(thread, LUA_GLOBALSINDEX, handler);
    return thread;
}

void Vm::finish(Environment& environment, lua_State* thread, int arguments) {
    const int reference = lua_ref(environment.state, -1);
    lua_pop(environment.state, 1);
    resume(environment, thread, reference, arguments);
}

void Vm::resume(Environment& environment, lua_State* thread, int reference, int arguments) {
    if (!running_.thread) enter();
    const bool limited = std::exchange(limited_, true);
    const Running previous = std::exchange(running_, {&environment, thread});
    ++nesting_;
    const int status = lua_resume(thread, previous.thread, arguments);
    --nesting_;
    limited_ = limited;
    running_ = previous;

    if (status == LUA_YIELD) {
        if (const double seconds = std::exchange(requestedWait_, -1); seconds >= 0) {
            waiting_.push_back({time_ + seconds, nextOrder_++, &environment, thread, reference});
            return;
        }
        log::error("{}: coroutine.yield fora de uma corrotina", environment.asset.text());
    } else if (status != LUA_OK) {
        report(environment, thread);
    }
    lua_unref(main_, reference);
    if (!running_.thread) leave();
}

void Vm::checkNesting(lua_State* L) const {
    if (nesting_ >= kMaxNesting) luaL_error(L, "scripts chamando uns aos outros sem fim");
}

void Vm::callStep(Environment& environment, float seconds) {
    lua_State* L = environment.state;
    if (environment.stepFailed || !lua_checkstack(L, 2)) return;
    if (lua_rawgetfield(L, LUA_GLOBALSINDEX, "onStep") != LUA_TFUNCTION) {
        lua_pop(L, 1);
        return;
    }
    lua_pushnumber(L, seconds);
    enter();
    running_ = {&environment, L};
    limited_ = true;
    const int status = lua_pcall(L, 1, 0, 0);
    limited_ = false;
    running_ = {};
    if (status == LUA_OK) return;
    environment.stepFailed = true;
    report(environment, L);
    log::error("{}: onStep parou de ser chamado", environment.asset.text());
    leave();
}

void Vm::advance(float seconds) {
    time_ += seconds;
    std::vector<Waiting> ready;
    std::erase_if(waiting_, [&](const Waiting& entry) {
        if (entry.until > time_ + 1e-6) return false;
        ready.push_back(entry);
        return true;
    });
    std::ranges::sort(ready, [](const Waiting& a, const Waiting& b) {
        return a.until != b.until ? a.until < b.until : a.order < b.order;
    });
    for (const Waiting& entry : ready) resume(*entry.environment, entry.thread, entry.reference, 0);
}

void Vm::report(Environment& environment, lua_State* thread) {
    const char* text = lua_tostring(thread, -1);
    const std::string message = text ? text : "erro sem texto";
    lua_pop(thread, 1);
    if (++environment.errors > kMaxReports) return;
    log::error("Script: {}", message);
    if (environment.errors == kMaxReports) log::error("Script: outros erros de {} serão omitidos", environment.asset.text());
}

// ---- funções comuns a todos os scripts

int Vm::print(lua_State* L) {
    std::string line;
    for (int i = 1; i <= lua_gettop(L); ++i) {
        size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        if (i > 1) line += ' ';
        line.append(text, size);
        lua_pop(L, 1);
    }
    log::info("{}", line);
    return 0;
}

int Vm::wait(lua_State* L) {
    Vm& vm = of(L);
    const double seconds = luaL_optnumber(L, 1, 0);
    if (!(seconds >= 0 && seconds < 1e9)) luaL_error(L, "tempo de espera inválido");
    if (L != vm.running_.thread || !lua_isyieldable(L))
        luaL_error(L, "wait não funciona em onStep, em módulos nem em coroutine; use spawn(função)");
    vm.requestedWait_ = seconds;
    return lua_yield(L, 0);
}

int Vm::spawn(lua_State* L) {
    Vm& vm = of(L);
    luaL_checktype(L, 1, LUA_TFUNCTION);
    vm.checkNesting(L);
    const int arguments = lua_gettop(L) - 1;
    const Unlimited unlimited(vm);
    lua_State* thread = lua_newthread(L);
    const int reference = lua_ref(L, -1);
    lua_pop(L, 1);
    if (!lua_checkstack(thread, arguments + 1)) luaL_error(L, "argumentos demais");
    lua_xmove(L, thread, arguments + 1);
    vm.resume(*vm.running_.environment, thread, reference, arguments);
    return 0;
}

int Vm::require(lua_State* L) {
    Vm& vm = of(L);
    const std::string name = std::string(luaL_checkstring(L, 1)) + ".luau";
    if (const auto known = vm.modules_.find(name); known != vm.modules_.end()) {
        if (known->second == kLoading) luaL_error(L, "%s depende de si mesmo", name.c_str());
        lua_getref(L, known->second);
        return 1;
    }

    const Unlimited unlimited(vm);
    // As globais do módulo são dele, e não de quem o pediu primeiro.
    lua_State* thread = lua_newthread(vm.main_);
    const int pinned = lua_ref(vm.main_, -1);
    lua_pop(vm.main_, 1);
    luaL_sandboxthread(thread);
    vm.modules_[name] = kLoading;
    std::string failure;
    try {
        vm.pushChunk(thread, name);
        const int base = lua_gettop(thread) - 1;
        vm.limited_ = true;
        const int status = lua_pcall(thread, 0, LUA_MULTRET, 0);
        vm.limited_ = false;
        if (status != LUA_OK) {
            const char* text = lua_tostring(thread, -1);
            failure = text ? text : name + ": erro sem texto";
        } else if (lua_gettop(thread) - base != 1 || lua_isnil(thread, -1)) {
            failure = name + ": um módulo precisa terminar com return e um valor";
        }
    } catch (const std::runtime_error& error) {
        failure = error.what();
    }
    if (!failure.empty()) {
        vm.modules_.erase(name);
        lua_unref(L, pinned);
        luaL_error(L, "%s", failure.c_str());
    }
    vm.modules_[name] = lua_ref(thread, -1);
    lua_xmove(thread, L, 1);
    lua_unref(L, pinned);
    return 1;
}

} // namespace eng::script
