#pragma once

#include "chance/chance.h"
#include "session/link.h"
#include "session/wire.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace session {

// Delays are in ticks, and `loss` is a share from 0 to 1.
struct LagOptions {
    int delay = 0;
    int jitter = 0;
    float loss = 0.0F;
    std::uint64_t seed = 1;
};

// Simulates a slow and lossy network between a host's link and a client's.
class LaggedLink {
public:
    // With a `reader`, messages are also encoded and decoded, as on a network.
    LaggedLink(std::shared_ptr<Link> host_end, const LagOptions& options,
               std::unique_ptr<MessageReader> reader = nullptr);

    [[nodiscard]] const std::shared_ptr<Link>& get_link() const {
        return client_end_;
    }

    // Moves everything along by one tick.
    void advance();

    struct Traffic {
        std::uint64_t messages = 0;
        std::uint64_t bytes = 0;
        std::uint64_t unreadable = 0;
    };
    [[nodiscard]] const Traffic& get_traffic() const {
        return traffic_;
    }

private:
    template <typename Message> struct DelayedMessage {
        std::uint64_t arrives_at = 0;
        Message message;
    };

    [[nodiscard]] std::uint64_t choose_arrival();
    [[nodiscard]] bool choose_loss();
    [[nodiscard]] std::optional<ClientMessage> encode_and_decode(const ClientMessage& message);
    [[nodiscard]] std::optional<HostMessage> encode_and_decode(HostMessage message);

    std::shared_ptr<Link> host_end_;
    std::shared_ptr<Link> client_end_;
    LagOptions options_;
    std::unique_ptr<MessageReader> reader_;
    Traffic traffic_;
    chance::Stream chance_;
    std::uint64_t now_ = 0;
    std::vector<DelayedMessage<ClientMessage>> to_host_;
    std::vector<DelayedMessage<HostMessage>> to_client_;
    // When the last message that must stay in order arrives.
    std::uint64_t last_ordered_to_host_ = 0;
    std::uint64_t last_ordered_to_client_ = 0;
};

} // namespace session
