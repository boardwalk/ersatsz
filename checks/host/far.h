#pragma once

#include "game/messages.h"
#include "session/lag.h"
#include "session/predictor.h"
#include "session/server.h"
#include "sim/input.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

// A client with a slow link, whose simulation predicts ahead of the host's.
struct Far {
    // With `reading`, all messages are sent as bytes.
    Far(session::Server& host, const session::LagOptions& setup,
        std::unique_ptr<session::MessageReader> reading = nullptr)
        : lag(host.connect(), setup, std::move(reading)), ahead(lag.get_link()) {}

    // A tick of the client and the link. The host's tick comes after it.
    void run_tick(const std::map<session::Seat, sim::Input>& asked = {}) {
        for (const session::HostMessage& told : ahead.receive_messages()) {
            if (const auto* welcome = std::get_if<game::Welcome>(&told)) {
                welcomes.push_back(*welcome);
            } else if (std::holds_alternative<game::JoinRefused>(told)) {
                refusals += 1;
            } else if (std::holds_alternative<game::CharacterList>(told)) {
                listed += 1;
            } else if (std::holds_alternative<game::LoginDenied>(told)) {
                denied += 1;
            }
        }
        ahead.run_tick(asked);
        const session::PredictionStats stats = ahead.get_stats();
        if (ahead.get_simulation() != nullptr) {
            looked[stats.predicted] = ahead.get_simulation()->hash();
            furthest = std::max(furthest, stats.predicted - stats.confirmed);
        }
        lag.advance();
    }
    void run_both(session::Server& host, const std::map<session::Seat, sim::Input>& asked = {}) {
        run_tick(asked);
        host.run_tick();
        hosted[host.get_simulation().get_tick()] = host.get_simulation().hash();
    }

    // The number of ticks compared, and if all were predicted exactly.
    struct Alike {
        int ticks = 0;
        bool all = true;
    };
    [[nodiscard]] Alike compare_ticks(std::uint64_t from) const {
        Alike found;
        for (auto each = hosted.lower_bound(from); each != hosted.end(); ++each) {
            const auto ahead_of = looked.find(each->first);
            if (ahead_of != looked.end()) {
                found.ticks += 1;
                found.all = found.all && ahead_of->second == each->second;
            }
        }
        return found;
    }

    session::LaggedLink lag;
    session::Predictor ahead;
    std::vector<game::Welcome> welcomes;
    int refusals = 0;
    std::size_t listed = 0;
    int denied = 0;
    // The hash of each tick, as last predicted by the client and as run by the
    // host.
    std::map<std::uint64_t, std::uint64_t> looked;
    std::map<std::uint64_t, std::uint64_t> hosted;
    // The most ticks the client has been ahead of what the host confirmed.
    std::uint64_t furthest = 0;
};

inline float measure_distance(const world::Position& a, const world::Position& b) {
    const world::Vec3 between = world::get_offset(a, b);
    return std::hypot(between.x, between.y, between.z);
}

// Turns every `side` ticks, and jumps in the middle of each side.
inline sim::Input walk_square(int tick, int side) {
    // East, south, west and north.
    constexpr std::array<float, 4> kEast = {1.0F, 0.0F, -1.0F, 0.0F};
    constexpr std::array<float, 4> kSouth = {0.0F, 1.0F, 0.0F, -1.0F};
    const std::size_t way = static_cast<std::size_t>(tick / side) % kEast.size();
    sim::Input input = sim::make_push_input(kEast.at(way), kSouth.at(way));
    if (tick % side == side / 2) {
        sim::push_control(input, sim::kJumpControl);
    }
    return input;
}

} // namespace hostcheck
