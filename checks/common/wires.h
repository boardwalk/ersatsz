#pragma once

#include "chance/chance.h"
#include "net/datagrams.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace check {

// The made-up network. Its choices come from a fixed seed, so every run is the
// same.
struct Wires {
    struct Crossing {
        std::uint64_t due = 0;
        net::Address from;
        std::string bytes;
    };

    void send(const net::Address& from, const net::Address& asked, std::string_view bytes) {
        sent[from] += 1;
        constexpr std::uint64_t kParts = 1000;
        // A machine may be reached at one address and answer from another.
        const auto other = also.find(asked);
        const net::Address to = other == also.end() ? asked : other->second;
        if (chance.get_next() % kParts < loss) {
            return;
        }
        const int times = chance.get_next() % kParts < twice ? 2 : 1;
        std::string carried(bytes);
        // Changes one byte in every `spoil` sealed packets.
        if (spoil > 0 && !carried.empty() && carried.front() == '\x04' && ++packets % spoil == 0) {
            char& middle = carried[carried.size() / 2];
            middle = middle == 'x' ? 'y' : 'x';
            spoiled += 1;
        }
        for (int time = 0; time < times; ++time) {
            const std::uint64_t more = jitter > 0 ? chance.get_next() % (jitter + 1) : 0;
            crossing[to].push_back({.due = now + delay + more, .from = from, .bytes = carried});
        }
    }

    std::optional<std::pair<net::Address, std::string>> receive(const net::Address& at) {
        std::deque<Crossing>& coming = crossing[at];
        const auto due =
            std::ranges::find_if(coming, [&](const Crossing& each) { return each.due <= now; });
        if (due == coming.end()) {
            return std::nullopt;
        }
        std::pair<net::Address, std::string> come(due->from, std::move(due->bytes));
        coming.erase(due);
        return come;
    }

    // `loss` and `twice` are out of a thousand. `delay` is in ticks, and
    // `jitter` is the most that is added to it.
    std::uint64_t loss = 0;
    std::uint64_t twice = 0;
    std::uint64_t delay = 1;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
    chance::Stream chance{11};
    std::map<net::Address, std::deque<Crossing>> crossing;
    // The packets that each end has sent, lost ones included.
    std::map<net::Address, std::uint64_t> sent;
    // Maps an extra address of a machine to its main one.
    std::map<net::Address, net::Address> also;
    // Zero spoils nothing.
    std::uint64_t spoil = 0;
    std::uint64_t packets = 0;
    std::uint64_t spoiled = 0;
};

class End final : public net::Datagrams {
public:
    End(Wires& wires, const net::Address& at) : wires_(wires), at_(at) {}

    void send(const net::Address& to, std::string_view bytes) override {
        wires_.send(at_, to, bytes);
    }
    [[nodiscard]] std::optional<std::pair<net::Address, std::string>> receive() override {
        return wires_.receive(at_);
    }

private:
    Wires& wires_;
    net::Address at_;
};

} // namespace check
