#pragma once

#include "session/link.h"
#include "session/replica.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace session {

// `confirmed` and `predicted` are ticks. Mismatches are ticks that differed
// from the host's, which is always a bug.
struct PredictionStats {
    std::uint64_t confirmed = 0;
    std::uint64_t predicted = 0;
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

    // Usually predicts one tick. Sometimes it predicts more or none, to stay
    // just far enough ahead of the host.
    void run_tick(const std::map<Seat, game::Input>& inputs);

    // The predicted simulation, or null until the host has sent one.
    [[nodiscard]] const game::Simulation* get_simulation() const;
    [[nodiscard]] const game::Simulation* get_confirmed_simulation() const;
    [[nodiscard]] const std::map<game::Entity, game::Look>& get_looks() const {
        return looks_;
    }

    [[nodiscard]] PredictionStats get_stats() const;

private:
    struct TickInputs {
        game::Inputs inputs;
        game::Rules rules;
    };

    void apply_updates();
    void redo_predictions();
    [[nodiscard]] TickInputs predict_inputs(std::uint64_t tick) const;
    void step_predicted(std::uint64_t tick);
    [[nodiscard]] std::uint64_t convert_to_ticks(double seconds) const;
    [[nodiscard]] int choose_tick_count();

    std::shared_ptr<Link> link_;
    std::unique_ptr<Replica> confirmed_;
    std::unique_ptr<Replica> predicted_;
    // Updates that arrived before an earlier one.
    std::map<std::uint64_t, TickUpdate> pending_updates_;
    std::uint64_t newest_tick_ = 0;
    std::map<game::Entity, Seat> seats_;
    std::map<game::Entity, game::Look> looks_;
    // Inputs of this client's players, by tick.
    std::map<std::uint64_t, std::map<Seat, game::Input>> own_inputs_;
    std::map<std::uint64_t, std::uint64_t> predicted_hashes_;
    // Inputs from ticks when nothing was predicted.
    std::map<Seat, game::Input> unsent_inputs_;
    TickInputs last_confirmed_;
    bool mispredicted_ = false;
    // The lowest number that the host reported lately, from this many reports.
    std::optional<std::int64_t> min_ticks_early_;
    std::uint64_t samples_ = 0;
    // Ticks to wait for reports that reflect the last adjustment.
    int cooldown_ = 0;
    PredictionStats stats_;
};

} // namespace session
