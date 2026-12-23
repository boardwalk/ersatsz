#include "session/lag.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>

namespace session {

LaggedLink::LaggedLink(std::shared_ptr<Link> host_end, const LagOptions& options,
                       std::unique_ptr<MessageReader> reader)
    : host_end_(std::move(host_end)), client_end_(std::make_shared<Link>()), options_(options),
      reader_(std::move(reader)), chance_(options.seed) {}

std::optional<ClientMessage> LaggedLink::encode_and_decode(const ClientMessage& message) {
    if (!reader_) {
        return message;
    }
    const std::string wire = encode_message(message);
    std::optional<ClientMessage> decoded = decode_client_message(wire);
    traffic_.messages += 1;
    traffic_.bytes += wire.size();
    traffic_.unreadable += decoded ? 0 : 1;
    return decoded;
}

std::optional<HostMessage> LaggedLink::encode_and_decode(HostMessage message) {
    if (!reader_) {
        return message;
    }
    const std::string wire = encode_message(message);
    std::optional<HostMessage> decoded = wire.empty() ? std::nullopt : reader_->decode(wire);
    traffic_.messages += 1;
    traffic_.bytes += wire.size();
    traffic_.unreadable += decoded ? 0 : 1;
    return decoded;
}

std::uint64_t LaggedLink::choose_arrival() {
    const auto extra = options_.jitter > 0
                           ? chance_.get_next() % (static_cast<std::uint64_t>(options_.jitter) + 1)
                           : std::uint64_t{0};
    return now_ + static_cast<std::uint64_t>(std::max(options_.delay, 0)) + extra;
}

bool LaggedLink::choose_loss() {
    // Uses whole numbers, because the standard library's distributions differ
    // between machines.
    constexpr std::uint64_t kParts = 1U << 20U;
    const auto share = static_cast<std::uint64_t>(static_cast<double>(options_.loss) *
                                                  static_cast<double>(kParts));
    return options_.loss > 0.0F && chance_.get_next() % kParts < share;
}

void LaggedLink::advance() {
    for (; !client_end_->to_host.empty(); client_end_->to_host.pop_front()) {
        const ClientMessage& message = client_end_->to_host.front();
        const bool loose = can_be_lost(message);
        if (loose && choose_loss()) {
            continue;
        }
        std::uint64_t arrives_at = choose_arrival();
        if (!loose) {
            arrives_at = std::max(arrives_at, last_ordered_to_host_);
            last_ordered_to_host_ = arrives_at;
        }
        if (const std::optional<ClientMessage> received = encode_and_decode(message)) {
            to_host_.push_back({.arrives_at = arrives_at, .message = *received});
        }
    }
    for (; !host_end_->to_client.empty(); host_end_->to_client.pop_front()) {
        HostMessage& message = host_end_->to_client.front();
        const bool loose = can_be_lost(message);
        if (loose && choose_loss()) {
            continue;
        }
        std::uint64_t arrives_at = choose_arrival();
        if (!loose) {
            arrives_at = std::max(arrives_at, last_ordered_to_client_);
            last_ordered_to_client_ = arrives_at;
        }
        if (std::optional<HostMessage> received = encode_and_decode(std::move(message))) {
            to_client_.push_back({.arrives_at = arrives_at, .message = std::move(*received)});
        }
    }
    const auto deliver = [this](auto& messages, auto& queue) {
        std::ranges::stable_sort(messages, {}, [](const auto& each) { return each.arrives_at; });
        std::size_t count = 0;
        for (; count < messages.size() && messages[count].arrives_at <= now_; ++count) {
            queue.push_back(std::move(messages[count].message));
        }
        messages.erase(messages.begin(), messages.begin() + static_cast<std::ptrdiff_t>(count));
    };
    deliver(to_host_, host_end_->to_host);
    deliver(to_client_, client_end_->to_client);
    now_ += 1;
}

} // namespace session
