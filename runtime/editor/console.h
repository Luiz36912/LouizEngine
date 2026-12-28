#pragma once
#include <engine/core/log.h>

#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace eng {

// Painel com as mensagens do log, inclusive as dos scripts.
class Console {
public:
    Console();
    ~Console();
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

    void draw(); // dentro de uma janela do ImGui
    size_t errors() const { return errors_; } // desde a última limpeza

private:
    struct Line {
        log::Level level{};
        std::string text;
    };

    std::mutex mutex_; // protege incoming_: o log chega de qualquer thread
    std::vector<Line> incoming_;
    std::deque<Line> lines_;
    size_t errors_ = 0;
    bool onlyProblems_ = false;
};

} // namespace eng
