#pragma once
#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace eng {

// Dados binários de um componente. O conteúdo não muda depois de pronto: copiar custa o mesmo que copiar um ponteiro.
class Blob {
public:
    Blob() = default;
    explicit Blob(std::vector<std::byte> data) {
        if (!data.empty()) data_ = std::make_shared<const std::vector<std::byte>>(std::move(data));
    }
    explicit Blob(std::span<const std::byte> data) : Blob(std::vector(data.begin(), data.end())) {}

    std::span<const std::byte> bytes() const { return data_ ? std::span(*data_) : std::span<const std::byte>{}; }
    bool empty() const { return !data_; }

    friend bool operator==(const Blob& a, const Blob& b) { return a.data_ == b.data_ || std::ranges::equal(a.bytes(), b.bytes()); }

private:
    std::shared_ptr<const std::vector<std::byte>> data_;
};

} // namespace eng
