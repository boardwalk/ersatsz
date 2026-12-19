#include "remote/lag.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>

namespace remote {

Lag::Lag(std::shared_ptr<host::Link> host_end, const LagSetup& setup,
         std::unique_ptr<host::Reading> reading)
    : host_end_(std::move(host_end)), client_end_(std::make_shared<host::Link>()), setup_(setup),
      reading_(std::move(reading)), chance_(setup.seed) {}

std::optional<host::Asked> Lag::as_sent(const host::Asked& asked) {
    if (!reading_) {
        return asked;
    }
    const std::string wire = host::wire_of(asked);
    std::optional<host::Asked> read = host::asked_of(wire);
    crossed_.things += 1;
    crossed_.bytes += wire.size();
    crossed_.garbled += read ? 0 : 1;
    return read;
}

std::optional<host::Told> Lag::as_sent(host::Told told) {
    if (!reading_) {
        return told;
    }
    // Read as it sets out, which is the order the things that must come in
    // order arrive in.
    const std::string wire = host::wire_of(told);
    std::optional<host::Told> read = wire.empty() ? std::nullopt : reading_->told(wire);
    crossed_.things += 1;
    crossed_.bytes += wire.size();
    crossed_.garbled += read ? 0 : 1;
    return read;
}

std::uint64_t Lag::due() {
    const auto more = setup_.jitter > 0
                          ? chance_() % (static_cast<std::uint64_t>(setup_.jitter) + 1)
                          : std::uint64_t{0};
    return now_ + static_cast<std::uint64_t>(std::max(setup_.delay, 0)) + more;
}

bool Lag::lost() {
    // The engine's numbers are the same everywhere; what the standard
    // library makes of them is not.
    constexpr std::uint64_t kParts = 1U << 20U;
    const auto share =
        static_cast<std::uint64_t>(static_cast<double>(setup_.loss) * static_cast<double>(kParts));
    return setup_.loss > 0.0F && chance_() % kParts < share;
}

void Lag::advance() {
    for (; !client_end_->asked.empty(); client_end_->asked.pop_front()) {
        const host::Asked& asked = client_end_->asked.front();
        const bool may_be_lost = std::holds_alternative<host::Input>(asked) ||
                                 std::holds_alternative<host::Reached>(asked) ||
                                 std::holds_alternative<host::Looked>(asked);
        if (may_be_lost && lost()) {
            continue;
        }
        std::uint64_t at = due();
        if (!may_be_lost) {
            at = std::max(at, asked_in_order_);
            asked_in_order_ = at;
        }
        if (const std::optional<host::Asked> sent = as_sent(asked)) {
            asked_.push_back({.due = at, .message = *sent});
        }
    }
    for (; !host_end_->told.empty(); host_end_->told.pop_front()) {
        host::Told& told = host_end_->told.front();
        const bool may_be_lost = std::holds_alternative<host::Ticked>(told);
        if (may_be_lost && lost()) {
            continue;
        }
        std::uint64_t at = due();
        if (!may_be_lost) {
            at = std::max(at, told_in_order_);
            told_in_order_ = at;
        }
        if (std::optional<host::Told> sent = as_sent(std::move(told))) {
            told_.push_back({.due = at, .message = std::move(*sent)});
        }
    }
    // What is due arrives, the earliest due first, and of those due
    // together the first sent first.
    const auto arrive = [this](auto& crossing, auto& end) {
        std::ranges::stable_sort(crossing, {}, [](const auto& each) { return each.due; });
        std::size_t arrived = 0;
        for (; arrived < crossing.size() && crossing[arrived].due <= now_; ++arrived) {
            end.push_back(std::move(crossing[arrived].message));
        }
        crossing.erase(crossing.begin(), crossing.begin() + static_cast<std::ptrdiff_t>(arrived));
    };
    arrive(asked_, host_end_->asked);
    arrive(told_, client_end_->told);
    now_ += 1;
}

} // namespace remote
