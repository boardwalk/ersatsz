#pragma once

#include "chance/chance.h"
#include "net/datagrams.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace hostcheck {

// A made-up network that delays and loses packets. Its choices come from a
// fixed seed, so every run is the same.
struct Wires {
    struct Crossing {
        std::uint64_t due = 0;
        net::Address from;
        std::string bytes;
    };

    // Out of a thousand packets. `jitter` is the most ticks added to a packet's
    // one.
    std::uint64_t loss = 0;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
    chance::Stream chance{21};
    std::map<net::Address, std::deque<Crossing>> crossing;
    // The packets that each end has sent, lost ones included.
    std::map<net::Address, std::uint64_t> sent;
};

class End final : public net::Datagrams {
public:
    End(Wires& wires, const net::Address& at) : wires_(wires), at_(at) {}

    void send(const net::Address& to, std::string_view bytes) override {
        wires_.sent[at_] += 1;
        if (wires_.chance.get_next() % 1000 < wires_.loss) {
            return;
        }
        const std::uint64_t more =
            wires_.jitter > 0 ? wires_.chance.get_next() % (wires_.jitter + 1) : 0;
        wires_.crossing[to].push_back(
            {.due = wires_.now + 1 + more, .from = at_, .bytes = std::string(bytes)});
    }

    [[nodiscard]] std::optional<std::pair<net::Address, std::string>> receive() override {
        std::deque<Wires::Crossing>& coming = wires_.crossing[at_];
        const auto due = std::ranges::find_if(
            coming, [&](const Wires::Crossing& each) { return each.due <= wires_.now; });
        if (due == coming.end()) {
            return std::nullopt;
        }
        std::pair<net::Address, std::string> come(due->from, std::move(due->bytes));
        coming.erase(due);
        return come;
    }

private:
    Wires& wires_;
    net::Address at_;
};

} // namespace hostcheck
