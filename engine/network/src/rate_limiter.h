#pragma once
#include <engine/network/connection.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace eng::net {

// Quantas vezes algo pode acontecer: até burst de uma vez e, depois, perSecond por segundo.
class Allowance {
public:
    bool take(Seconds now, double perSecond, double burst, double cost = 1) {
        used_ = std::max(used_ - std::max(now - last_, 0.0) * perSecond, 0.0);
        last_ = now;
        const bool allowed = used_ + cost <= burst;
        used_ = std::min(used_ + cost, burst);
        return allowed;
    }

private:
    double used_ = 0;
    Seconds last_ = 0;
};

// Um limite por endereço, em memória fixa. Dois endereços podem dividir a mesma conta; quais, depende
// de um sorteio, para ninguém poder escolher a de outra pessoa.
class AddressAllowance {
public:
    AddressAllowance(double perSecond, double burst, uint64_t secret)
        : perSecond_(perSecond), burst_(burst), secret_(secret | 1) {}
    bool take(uint32_t ip, Seconds now, double cost = 1) {
        const uint64_t mixed = (ip ^ secret_ >> 32) * secret_;
        return accounts_[(mixed ^ mixed >> 32) % accounts_.size()].take(now, perSecond_, burst_, cost);
    }

private:
    double perSecond_;
    double burst_;
    uint64_t secret_;
    std::array<Allowance, 1024> accounts_{};
};

} // namespace eng::net
