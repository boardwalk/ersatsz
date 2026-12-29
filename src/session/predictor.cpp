#include "session/predictor.h"

#include "logging/logging.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace session {

namespace {

const logging::Tag kLog("session");

// Inputs should reach the host this long before they are needed.
constexpr double kMinSecondsEarly = 2.0 / 60.0;
// Being this much earlier is fine. Beyond that, slow down after a while.
constexpr double kExtraSecondsEarly = 1.0 / 60.0;
constexpr double kSecondsToSlowDown = 1.0;
// The most to catch up at once.
constexpr double kMaxExtraSeconds = 0.2;
// Send the inputs of the latest ticks again after a change, in case some were lost.
constexpr std::uint64_t kInputTicksSent = 3;
// Tell the host this often that nothing changed. It lets go of all controls after silence.
constexpr double kQuietSeconds = 0.1;
// Without news from the host for this long, stop and wait.
constexpr double kMaxPredictedSeconds = 2.0;

} // namespace

Predictor::Predictor(std::shared_ptr<Link> link) : link_(std::move(link)) {
    link_->to_host.emplace_back(Follow{.resend = true});
}

const game::Simulation* Predictor::get_simulation() const {
    return predicted_ && predicted_->is_started() ? &predicted_->get_simulation() : nullptr;
}

const game::Simulation* Predictor::get_confirmed_simulation() const {
    return confirmed_ && confirmed_->is_started() ? &confirmed_->get_simulation() : nullptr;
}

PredictionStats Predictor::get_stats() const {
    PredictionStats stats = stats_;
    if (get_simulation() != nullptr) {
        stats.confirmed = confirmed_->get_simulation().get_tick();
        stats.predicted = predicted_->get_simulation().get_tick();
    }
    return stats;
}

std::vector<HostMessage> Predictor::receive_messages() {
    std::vector<HostMessage> others;
    for (; !link_->to_client.empty(); link_->to_client.pop_front()) {
        HostMessage& message = link_->to_client.front();
        if (std::unique_ptr<game::FollowerWorld> world = game::create_follower_world(message)) {
            confirmed_ = std::make_unique<Replica>(std::move(world));
            predicted_ = std::make_unique<Replica>(game::create_follower_world(message));
        } else if (confirmed_ == nullptr) {
            continue;
        } else if (const auto* started = std::get_if<FollowStarted>(&message)) {
            has_logged_mismatch_ = false;
            if (!confirmed_->start(*started) || !predicted_->copy_from(*confirmed_)) {
                count_mismatch();
            }
            pending_updates_.clear();
            predicted_hashes_.clear();
            continue;
        } else if (std::holds_alternative<FollowStopped>(message)) {
            pending_updates_.clear();
            link_->to_host.emplace_back(Follow{.resend = true});
            continue;
        } else if (const auto* lead = std::get_if<Lead>(&message)) {
            min_ticks_early_ = std::min(min_ticks_early_.value_or(lead->ticks), lead->ticks);
            continue;
        } else if (const auto* shared = std::get_if<SharedUpdate>(&message)) {
            const TickUpdate* const update = shared->update.get();
            newest_tick_ = std::max(newest_tick_, update->tick);
            // The host may send a tick again before it hears that it arrived.
            if (confirmed_->is_started() &&
                update->tick > confirmed_->get_simulation().get_tick()) {
                pending_updates_.emplace(update->tick, shared->update);
            }
            continue;
        } else if (const auto* assigned = std::get_if<SeatAssigned>(&message)) {
            std::erase_if(seats_, [&](const auto& seat) { return seat.second == assigned->seat; });
            seats_[assigned->entity] = assigned->seat;
        } else if (const auto* cleared = std::get_if<SeatCleared>(&message)) {
            std::erase_if(seats_, [&](const auto& seat) { return seat.second == cleared->seat; });
        }
        confirmed_->prepare(message);
        others.push_back(std::move(message));
    }
    if (get_simulation() != nullptr) {
        apply_updates();
        if (mispredicted_) {
            redo_predictions();
        }
    }
    return others;
}

// Always a bug. Later ticks of the same session differ too, so only the first is logged.
void Predictor::count_mismatch() {
    stats_.mismatches += 1;
    if (!std::exchange(has_logged_mismatch_, true)) {
        logging::log_error(kLog, "tick {} differs from the server's, which is a bug",
                           confirmed_->get_simulation().get_tick());
    }
}

void Predictor::apply_updates() {
    while (!pending_updates_.empty() && confirmed_->can_apply(*pending_updates_.begin()->second)) {
        const std::shared_ptr<const TickUpdate> kept = pending_updates_.begin()->second;
        const TickUpdate& update = *kept;
        // Predictions assume that nothing else happens. The hash does not cover
        // all of what else can, such as new places.
        const bool only_inputs = update.dropped_parts.empty() && update.changes.empty() &&
                                 update.full_parts.empty() && update.empty_parts.empty() &&
                                 update.start_changes.empty() && update.full_parts_after.empty();
        // Compare results and not inputs: a wrong guess often changes nothing,
        // and if it matters later, that tick differs.
        const auto predicted = predicted_hashes_.find(update.tick);
        const bool is_guessed = only_inputs && predicted != predicted_hashes_.end();
        if (!is_guessed || predicted->second != update.hash) {
            // After the first one, the later predictions were built on it.
            stats_.wrong_guesses += is_guessed && !mispredicted_ ? 1 : 0;
            mispredicted_ = true;
        }
        if (!confirmed_->apply_tick(update)) {
            count_mismatch();
        }
        own_inputs_.erase(own_inputs_.begin(), own_inputs_.upper_bound(update.tick));
        predicted_hashes_.erase(predicted_hashes_.begin(),
                                predicted_hashes_.upper_bound(update.tick));
        pending_updates_.erase(pending_updates_.begin());
    }
    pending_updates_.erase(pending_updates_.begin(),
                           pending_updates_.upper_bound(confirmed_->get_simulation().get_tick()));
}

void Predictor::redo_predictions() {
    mispredicted_ = false;
    const timing::Tick confirmed = confirmed_->get_simulation().get_tick();
    const timing::Tick predicted = predicted_->get_simulation().get_tick();
    if (!predicted_->copy_from(*confirmed_)) {
        count_mismatch();
    }
    predicted_hashes_.clear();
    for (timing::Tick tick = confirmed + 1; tick <= predicted; tick = tick + 1) {
        step_predicted(tick);
        stats_.repeated_ticks += 1;
    }
}

Predictor::TickInputs Predictor::predict_inputs(timing::Tick tick) const {
    TickInputs guess{.inputs = {}, .rules = confirmed_->get_rules()};
    const game::Inputs& last_inputs = confirmed_->get_inputs();
    const auto own = own_inputs_.find(tick);
    for (const game::Entity id : predicted_->get_simulation().get_characters()) {
        const auto last_input = last_inputs.find(id);
        game::Input input = last_input == last_inputs.end()
                                ? game::Input{}
                                : game::predict_input(last_input->second);
        const auto seat = seats_.find(id);
        if (own != own_inputs_.end() && seat != seats_.end()) {
            const auto own_input = own->second.find(seat->second);
            if (own_input != own->second.end()) {
                input = own_input->second;
            }
        }
        guess.inputs[id] = input;
    }
    return guess;
}

void Predictor::step_predicted(timing::Tick tick) {
    const TickInputs guess = predict_inputs(tick);
    predicted_->step(guess.inputs, guess.rules);
    predicted_hashes_[tick] = predicted_->hash();
}

std::uint64_t Predictor::convert_to_ticks(double seconds) const {
    return confirmed_->get_simulation().get_tick_rate().convert_to_ticks(seconds);
}

int Predictor::choose_tick_count() {
    if (cooldown_ > 0) {
        cooldown_ -= 1;
        min_ticks_early_.reset();
        ticks_waited_ = 0;
        return 1;
    }
    if (!min_ticks_early_) {
        return 1;
    }
    ticks_waited_ += 1;
    const bool has_waited = ticks_waited_ >= convert_to_ticks(kSecondsToSlowDown);
    const auto most = static_cast<std::int64_t>(convert_to_ticks(kMaxExtraSeconds));
    const auto least =
        static_cast<std::int64_t>(std::max<std::uint64_t>(convert_to_ticks(kMinSecondsEarly), 1));
    const auto extra =
        static_cast<std::int64_t>(std::max<std::uint64_t>(convert_to_ticks(kExtraSecondsEarly), 1));
    int ticks = 1;
    if (*min_ticks_early_ < least) {
        ticks += static_cast<int>(std::min(least - *min_ticks_early_, most));
    } else if (has_waited && *min_ticks_early_ > least + extra) {
        ticks = 0;
    }
    if (ticks != 1 || has_waited) {
        min_ticks_early_.reset();
        ticks_waited_ = 0;
    }
    if (ticks != 1) {
        const std::uint64_t lead =
            predicted_->get_simulation().get_tick() - confirmed_->get_simulation().get_tick();
        cooldown_ = static_cast<int>(lead) + ticks + 2;
    }
    return ticks;
}

void Predictor::run_tick(const std::map<Seat, game::Input>& inputs) {
    if (get_simulation() == nullptr) {
        return;
    }
    if (predicted_->get_simulation().get_tick() < confirmed_->get_simulation().get_tick()) {
        redo_predictions();
    }
    const bool too_far =
        predicted_->get_simulation().get_tick() - confirmed_->get_simulation().get_tick() >=
        convert_to_ticks(kMaxPredictedSeconds);
    const int count = too_far ? 0 : choose_tick_count();
    if (count == 0) {
        for (const auto& [seat, input] : inputs) {
            const auto unsent = unsent_inputs_.find(seat);
            unsent_inputs_[seat] =
                unsent == unsent_inputs_.end() ? input : game::merge_inputs(unsent->second, input);
        }
    }
    for (int index = 0; index < count; ++index) {
        const timing::Tick tick = predicted_->get_simulation().get_tick() + 1;
        std::map<Seat, game::Input>& tick_inputs = own_inputs_[tick];
        for (const auto& [seat, input] : inputs) {
            const auto unsent = unsent_inputs_.find(seat);
            const game::Input current = index == 0 ? input : game::predict_input(input);
            tick_inputs[seat] = unsent == unsent_inputs_.end()
                                    ? current
                                    : game::merge_inputs(unsent->second, current);
        }
        unsent_inputs_.clear();
        if (tick_inputs != last_inputs_) {
            last_inputs_ = tick_inputs;
            recent_changes_[tick] = tick_inputs;
        }
        step_predicted(tick);
    }
    send_to_host(count);
}

// The host keeps an input until it gets another, so only changes are sent.
void Predictor::send_to_host(int new_ticks) {
    const timing::Tick tick = predicted_->get_simulation().get_tick();
    const timing::Tick received = confirmed_->get_simulation().get_tick();
    const timing::Tick newest = std::max(newest_tick_, received);
    const std::uint64_t ticks_sent =
        std::max(kInputTicksSent, static_cast<std::uint64_t>(new_ticks));
    std::erase_if(recent_changes_,
                  [&](const auto& each) { return each.first + ticks_sent <= tick; });
    // The host measures the round trip, and how far ahead this is, by the reports.
    if (recent_changes_.empty() && new_ticks == 1 && newest == last_reported_ &&
        received == last_received_ && tick < last_sent_ + convert_to_ticks(kQuietSeconds)) {
        return;
    }
    last_reported_ = newest;
    last_received_ = received;
    last_sent_ = tick;
    const std::map<timing::Tick, std::map<Seat, game::Input>> unchanged = {{tick, last_inputs_}};
    for (const auto& [at, inputs] : recent_changes_.empty() ? unchanged : recent_changes_) {
        for (const auto& [seat, input] : inputs) {
            link_->to_host.emplace_back(Input{.seat = seat, .input = input, .tick = at});
        }
    }
    link_->to_host.emplace_back(FollowProgress{
        .received = received,
        .predicted = tick,
        .newest = newest,
    });
}

} // namespace session
