#include "session/ahead.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <variant>

namespace session {

namespace {

// How many ticks ahead of the host, as the host finds it, a client keeps
// at the least: what it asks then arrives this many ticks before it is
// wanted, with what the way there can vary by to spare.
constexpr std::int64_t kMargin = 2;
// It stays ahead by no more than this over that, once it has watched for
// long enough to know: this many ticks.
constexpr std::int64_t kSlack = 1;
constexpr int kWatch = 60;
// The most ticks it gains at once when it finds itself short.
constexpr std::int64_t kMostGain = 12;
// What was asked for this many of the last ticks is sent each tick: any of
// it may be lost on the way.
constexpr std::size_t kSentAgain = 3;
// It looks no further ahead of what the host has told than this many
// ticks, two seconds: with nothing heard from the host for that long, it
// waits, since all of it is to take again when the host is heard.
constexpr std::uint64_t kFurthest = 120;

} // namespace

Ahead::Ahead(std::shared_ptr<Link> link) : link_(std::move(link)) {
    link_->asked.emplace_back(Follow{.resend = true});
}

const game::Simulation* Ahead::simulation() const {
    return ahead_ && ahead_->begun() ? &ahead_->simulation() : nullptr;
}

const game::Simulation* Ahead::told() const {
    return told_ && told_->begun() ? &told_->simulation() : nullptr;
}

AheadStats Ahead::stats() const {
    AheadStats stats = stats_;
    if (simulation() != nullptr) {
        stats.told = told_->simulation().get_tick();
        stats.ahead = ahead_->simulation().get_tick();
    }
    return stats;
}

std::vector<HostMessage> Ahead::hear() {
    std::vector<HostMessage> passed;
    for (; !link_->told.empty(); link_->told.pop_front()) {
        HostMessage& each = link_->told.front();
        if (std::unique_ptr<game::FollowerWorld> world = game::create_follower_world(each)) {
            // The game's world, twice over: as told, and as looked ahead to.
            told_ = std::make_unique<Replica>(std::move(world));
            ahead_ = std::make_unique<Replica>(game::create_follower_world(each));
        } else if (told_ == nullptr) {
            // Nothing comes before the world.
            continue;
        } else if (const auto* began = std::get_if<FollowStarted>(&each)) {
            if (!told_->began(*began) || !ahead_->match(*told_)) {
                stats_.apart += 1;
            }
            // From here, and nothing that went before.
            last_ = {};
            waiting_.clear();
            guessed_.clear();
            looks_.clear();
            for (const CharacterLook& looking : began->looks) {
                looks_[looking.character] = looking.look;
            }
            continue;
        } else if (std::holds_alternative<FollowStopped>(each)) {
            // The host gave up telling: asked again, it says how things
            // stand now, and goes on from there.
            waiting_.clear();
            link_->asked.emplace_back(Follow{.resend = true});
            continue;
        } else if (auto* ticked = std::get_if<TickUpdate>(&each)) {
            seen_ = std::max(seen_, ticked->tick);
            // One that has been taken already was told again before the
            // host heard it had come.
            if (told_->begun() && ticked->tick > told_->simulation().get_tick()) {
                waiting_.emplace(ticked->tick, std::move(*ticked));
            }
            continue;
        } else if (const auto* seated = std::get_if<SeatAssigned>(&each)) {
            std::erase_if(seats_, [&](const auto& seat) { return seat.second == seated->seat; });
            seats_[seated->entity] = seated->seat;
        } else if (const auto* unseated = std::get_if<SeatCleared>(&each)) {
            std::erase_if(seats_, [&](const auto& seat) { return seat.second == unseated->seat; });
        }
        passed.push_back(std::move(each));
    }
    if (simulation() != nullptr) {
        take_told();
        if (wrong_) {
            go_back();
        }
    }
    return passed;
}

// Takes the ticks told that can be taken, in order, and sees whether each
// came out as it was guessed.
void Ahead::take_told() {
    while (!waiting_.empty() && told_->ready_for(waiting_.begin()->second)) {
        const TickUpdate& ticked = waiting_.begin()->second;
        const auto guessed = guessed_.find(ticked.tick);
        // Anything done but the tick itself was not guessed.
        const bool only_ticked = ticked.dropped_parts.empty() && ticked.changes.empty() &&
                                 ticked.full_parts.empty() && ticked.empty_parts.empty() &&
                                 ticked.start_changes.empty() && ticked.full_parts_after.empty();
        if (guessed == guessed_.end() || !only_ticked || guessed->second.inputs != ticked.inputs ||
            guessed->second.rules != ticked.rules) {
            wrong_ = true;
        }
        if (!told_->ticked(ticked)) {
            stats_.apart += 1;
        }
        last_ = {.inputs = ticked.inputs, .rules = ticked.rules};
        if (ticked.ticks_early) {
            least_early_ =
                std::min(least_early_.value_or(*ticked.ticks_early), *ticked.ticks_early);
            watched_ += 1;
        }
        for (const CharacterLook& looking : ticked.looks) {
            looks_[looking.character] = looking.look;
        }
        // What was asked and guessed for it is done with.
        sent_.erase(sent_.begin(), sent_.upper_bound(ticked.tick));
        guessed_.erase(guessed_.begin(), guessed_.upper_bound(ticked.tick));
        waiting_.erase(waiting_.begin());
    }
    // Any that are left from before where it has got to came twice.
    waiting_.erase(waiting_.begin(), waiting_.upper_bound(told_->simulation().get_tick()));
}

// Has what is ahead be as the host last told, and takes again every tick
// it had looked ahead to since.
void Ahead::go_back() {
    wrong_ = false;
    const std::uint64_t told = told_->simulation().get_tick();
    const std::uint64_t ahead = ahead_->simulation().get_tick();
    if (!ahead_->match(*told_)) {
        stats_.apart += 1;
    }
    guessed_.clear();
    if (ahead > told) {
        stats_.wrong += 1;
    }
    for (std::uint64_t tick = told + 1; tick <= ahead; ++tick) {
        look_ahead(tick);
        stats_.again += 1;
    }
}

// What the tick that leaves the simulation at `tick` is taken with, as far
// as is known: what the client's own players asked for it, if they did,
// and for every other character what it was asked last.
Ahead::Guess Ahead::guess(std::uint64_t tick) const {
    Guess made{.inputs = {}, .rules = last_.rules};
    const auto sent = sent_.find(tick);
    for (const game::Entity id : ahead_->simulation().get_characters()) {
        const auto last = last_.inputs.find(id);
        game::Input input =
            last == last_.inputs.end() ? game::Input{} : game::predict_input(last->second);
        const auto seat = seats_.find(id);
        if (sent != sent_.end() && seat != seats_.end()) {
            const auto asked = sent->second.find(seat->second);
            if (asked != sent->second.end()) {
                input = asked->second;
            }
        }
        made.inputs[id] = input;
    }
    return made;
}

void Ahead::look_ahead(std::uint64_t tick) {
    Guess made = guess(tick);
    ahead_->step(made.inputs, made.rules);
    guessed_[tick] = std::move(made);
}

// How many ticks to look ahead by now: one, unless the host has found the
// client too little ahead of it, or for a good while more than enough.
int Ahead::ticks_now() {
    if (wait_ > 0) {
        // What is told meanwhile is of before the last change.
        wait_ -= 1;
        least_early_.reset();
        watched_ = 0;
        return 1;
    }
    if (!least_early_) {
        return 1;
    }
    int ticks = 1;
    if (*least_early_ < kMargin) {
        ticks += static_cast<int>(std::min(kMargin - *least_early_, kMostGain));
    } else if (watched_ >= kWatch && *least_early_ > kMargin + kSlack) {
        ticks = 0;
    }
    if (ticks != 1 || watched_ >= kWatch) {
        least_early_.reset();
        watched_ = 0;
    }
    if (ticks != 1) {
        // Until the host has taken, and told of, ticks asked for after
        // this: about as long as the client is ahead by.
        const std::uint64_t by = ahead_->simulation().get_tick() - told_->simulation().get_tick();
        wait_ = static_cast<int>(by) + ticks + 2;
    }
    return ticks;
}

void Ahead::tick(const std::map<Seat, game::Input>& asked) {
    if (simulation() == nullptr) {
        return;
    }
    // Never behind the host: there is nothing to guess about a tick it
    // has told of.
    if (ahead_->simulation().get_tick() < told_->simulation().get_tick()) {
        go_back();
    }
    const bool far_enough =
        ahead_->simulation().get_tick() - told_->simulation().get_tick() >= kFurthest;
    const int ticks = far_enough ? 0 : ticks_now();
    if (ticks == 0) {
        for (const auto& [seat, input] : asked) {
            const auto kept = kept_.find(seat);
            kept_[seat] = kept == kept_.end() ? input : game::merge_inputs(kept->second, input);
        }
    }
    for (int taken = 0; taken < ticks; ++taken) {
        const std::uint64_t tick = ahead_->simulation().get_tick() + 1;
        std::map<Seat, game::Input>& sending = sent_[tick];
        for (const auto& [seat, input] : asked) {
            const auto kept = kept_.find(seat);
            // What is asked once is asked in the first of them.
            const game::Input now = taken == 0 ? input : game::predict_input(input);
            sending[seat] = kept == kept_.end() ? now : game::merge_inputs(kept->second, now);
        }
        kept_.clear();
        look_ahead(tick);
    }
    // What is asked for the last few ticks, and how far the client has
    // got.
    const std::size_t from = sent_.size() > kSentAgain ? sent_.size() - kSentAgain : 0;
    for (auto each = std::next(sent_.begin(), static_cast<std::ptrdiff_t>(from));
         each != sent_.end(); ++each) {
        for (const auto& [seat, input] : each->second) {
            link_->asked.emplace_back(Input{.seat = seat, .input = input, .tick = each->first});
        }
    }
    link_->asked.emplace_back(FollowProgress{
        .received = told_->simulation().get_tick(),
        .predicted = ahead_->simulation().get_tick(),
        .newest = std::max(seen_, told_->simulation().get_tick()),
    });
}

} // namespace session
