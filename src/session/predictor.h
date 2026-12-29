#pragma once

#include "session/link.h"
#include "session/replica.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace session {

// Mismatches are ticks that differed from the host's, which is always a bug.
struct PredictionStats {
    timing::Tick confirmed;
    timing::Tick predicted;
    // About inputs, such as one that came late. News from the host is not a guess.
    std::uint64_t wrong_guesses = 0;
    std::uint64_t repeated_ticks = 0;
    std::uint64_t mismatches = 0;
};

// A client's simulation that runs ahead of a distant host, so that players see
// their input at once. docs/session.md explains how.
class Predictor {
public:
    explicit Predictor(std::shared_ptr<Link> link);

    // Corrects wrong predictions. Returns the messages that are for the game.
    [[nodiscard]] std::vector<HostMessage> receive_messages();

    // Predicts one tick, or more or none to stay just far enough ahead of the host.
    void run_tick(const std::map<Seat, game::Input>& inputs);

    // The predicted simulation, or null until the host has sent one.
    [[nodiscard]] const game::Simulation* get_simulation() const;
    [[nodiscard]] const game::Simulation* get_confirmed_simulation() const;

    [[nodiscard]] PredictionStats get_stats() const;

private:
    struct TickInputs {
        game::Inputs inputs;
        game::Rules rules;
    };

    void count_mismatch();
    void apply_updates();
    void redo_predictions();
    [[nodiscard]] TickInputs predict_inputs(timing::Tick tick) const;
    void step_predicted(timing::Tick tick);
    [[nodiscard]] std::uint64_t convert_to_ticks(double seconds) const;
    [[nodiscard]] int choose_tick_count();
    void send_to_host(int new_ticks);

    std::shared_ptr<Link> link_;
    std::unique_ptr<Replica> confirmed_;
    std::unique_ptr<Replica> predicted_;
    // Updates that arrived before an earlier one.
    std::map<timing::Tick, std::shared_ptr<const TickUpdate>> pending_updates_;
    timing::Tick newest_tick_;
    std::map<game::Entity, Seat> seats_;
    // Inputs of this client's players, by tick.
    std::map<timing::Tick, std::map<Seat, game::Input>> own_inputs_;
    std::map<timing::Tick, std::uint32_t> predicted_hashes_;
    // Inputs from ticks when nothing was predicted.
    std::map<Seat, game::Input> unsent_inputs_;
    std::map<Seat, game::Input> last_inputs_;
    // By the tick when they changed. Sent a few times, in case one is lost.
    std::map<timing::Tick, std::map<Seat, game::Input>> recent_changes_;
    // From the last report, and the tick when it was sent.
    timing::Tick last_reported_;
    timing::Tick last_received_;
    timing::Tick last_sent_;
    bool mispredicted_ = false;
    // The lowest that the host reported lately, over this many ticks.
    std::optional<std::int64_t> min_ticks_early_;
    std::uint64_t ticks_waited_ = 0;
    // Ticks to wait for reports that reflect the last adjustment.
    int cooldown_ = 0;
    PredictionStats stats_;
    bool has_logged_mismatch_ = false;
};

} // namespace session
