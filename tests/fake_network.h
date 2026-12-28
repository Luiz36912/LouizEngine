#pragma once
#include <engine/network/packet_io.h>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <utility>
#include <vector>

// Rede simulada, com tempo controlado pelo teste e sempre com os mesmos sorteios.
class FakeNetwork {
public:
    double now = 0;
    double loss = 0;      // probabilidade de sumir
    double duplicate = 0; // probabilidade de chegar duas vezes
    double latency = 0;   // segundos
    double jitter = 0;    // atraso extra aleatório; troca a ordem

    // Vê, altera ou descarta (false) tudo que passa, como faria um intermediário.
    std::function<bool(eng::net::Address from, eng::net::Address to, std::vector<std::byte>& packet)> tap;

    class Endpoint final : public eng::net::PacketIo {
    public:
        Endpoint(FakeNetwork& network, eng::net::Address address) : network_(network), address_(address) {}
        void send(const eng::net::Address& to, std::span<const std::byte> packet) override {
            network_.send(address_, to, packet);
        }
        std::optional<size_t> receive(eng::net::Address& from, std::span<std::byte> buffer) override {
            return network_.receive(address_, from, buffer);
        }

    private:
        FakeNetwork& network_;
        eng::net::Address address_;
    };

    std::unique_ptr<Endpoint> open(eng::net::Address address) { return std::make_unique<Endpoint>(*this, address); }

private:
    struct Packet {
        eng::net::Address from;
        std::vector<std::byte> data;
    };

    double chance() { return static_cast<double>(random_()) / 4294967296.0; }

    void send(eng::net::Address from, eng::net::Address to, std::span<const std::byte> data) {
        std::vector<std::byte> packet(data.begin(), data.end());
        if (tap && !tap(from, to, packet)) return;
        const int copies = chance() < duplicate ? 2 : 1;
        for (int i = 0; i < copies; ++i)
            if (chance() >= loss)
                queues_[to].emplace(now + latency + jitter * chance(), Packet{from, packet});
    }

    std::optional<size_t> receive(eng::net::Address to, eng::net::Address& from, std::span<std::byte> buffer) {
        auto& queue = queues_[to];
        if (queue.empty() || queue.begin()->first > now) return std::nullopt;
        const Packet packet = std::move(queue.begin()->second);
        queue.erase(queue.begin());
        const size_t size = std::min(packet.data.size(), buffer.size());
        std::copy_n(packet.data.begin(), size, buffer.begin());
        from = packet.from;
        return size;
    }

    std::map<eng::net::Address, std::multimap<double, Packet>> queues_;
    std::mt19937 random_{11};
};
