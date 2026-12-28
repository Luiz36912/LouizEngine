#pragma once
#include <engine/core/json.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace eng {

// Valores com nome que duram entre partidas: os da partida em world.json e os de cada
// jogador em players/. A gravação é feita em outra thread, no máximo a cada poucos segundos,
// e troca o arquivo inteiro de uma vez: uma queda no meio deixa o anterior.
class SaveStore {
public:
    using Player = std::optional<uint32_t>; // vazio = da partida

    // Pasta vazia: vale só enquanto este objeto existir.
    explicit SaveStore(std::filesystem::path folder = {});
    ~SaveStore(); // grava o que faltar
    SaveStore(const SaveStore&) = delete;
    SaveStore& operator=(const SaveStore&) = delete;

    // player é um número único por pessoa conectada. key a identifica entre partidas e vira nome
    // de arquivo: só letras minúsculas, números e "-". Vazia: o progresso dela não é guardado.
    void addPlayer(uint32_t player, const std::string& key);
    void removePlayer(uint32_t player);

    const Json* find(const std::string& name, Player player = {}) const; // nullptr se não houver
    // Null apaga. Lança std::runtime_error se passar do tamanho máximo.
    void set(const std::string& name, Json value, Player player = {});
    void clear(Player player = {});

    void update(double now); // segundos; chame sempre, e ele grava quando for a hora
    void flush();            // grava tudo agora e espera terminar

private:
    struct Document {
        std::filesystem::path file; // vazio = não vai para o disco
        std::map<std::string, Json> values;
        size_t size = 0;
        uint64_t version = 0; // cresce a cada mudança
        uint64_t written = 0;
        bool open = true; // a pessoa está na partida
    };
    struct Job {
        std::string document;
        std::filesystem::path file;
        uint64_t version = 0;
        std::map<std::string, Json> values;
        std::string error; // preenchido por quem grava
    };

    void open(const std::string& key, std::filesystem::path file);
    Document& document(Player player);
    const Document& document(Player player) const;
    void startWriting();
    void finishWriting(); // espera, se preciso
    void forgetClosed();

    std::filesystem::path folder_;
    std::map<std::string, Document> documents_; // por key; "" é a partida
    std::map<uint32_t, std::string> players_;
    std::future<std::vector<Job>> writing_;
    double next_ = 0;
    bool failing_ = false; // já avisou
};

} // namespace eng
