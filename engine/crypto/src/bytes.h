#pragma once
#include <cstdint>
#include <iterator>
#include <type_traits>

namespace eng::crypto {

// A Monocypher usa uint8_t, e nós, std::byte.
template <class Bytes>
auto raw(Bytes&& bytes) {
    auto* data = std::data(bytes);
    using Raw = std::conditional_t<std::is_const_v<std::remove_pointer_t<decltype(data)>>, const uint8_t, uint8_t>;
    return reinterpret_cast<Raw*>(data);
}

} // namespace eng::crypto
