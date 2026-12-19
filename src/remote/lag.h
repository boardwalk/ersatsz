#pragma once

#include "host/link.h"
#include "host/wire.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace remote {

// How a link is made to behave as one between two machines does, counted
// in ticks: every message takes `delay` ticks to cross, and up to `jitter`
// more, by chance; and of the messages that may be lost, this share is,
// by chance. The same seed gives the same chances.
struct LagSetup {
    int delay = 0;
    int jitter = 0;
    float loss = 0.0F;
    std::uint64_t seed = 1;
};

// A link with a made-up way between its ends: a client's end, which this
// makes, and a host's end, which the host gave (Host::connect). What one
// end sends, the other has later.
//
// What is asked of a character for a tick, how far a client has got, and
// what a client is told of a tick may be lost, and may come out of order:
// that is how they are to be sent between machines, since each is soon
// out of date and is sent again or made up for. Everything else comes, in
// the order it was sent.
//
// With `reading`, everything crosses as bytes (host/wire.h), and is read
// from them at the other end with that, as it is between two machines.
// What cannot be put as bytes or read back does not arrive, and is
// counted.
class Lag {
public:
    Lag(std::shared_ptr<host::Link> host_end, const LagSetup& setup,
        std::unique_ptr<host::Reading> reading = nullptr);

    // The client's end.
    [[nodiscard]] const std::shared_ptr<host::Link>& link() const {
        return client_end_;
    }

    // One tick goes by: what each end has sent sets out, and what is due
    // at the other arrives.
    void advance();

    // How many things have crossed as bytes, how many bytes they were,
    // and how many could not be put as bytes or read back.
    struct Crossed {
        std::uint64_t things = 0;
        std::uint64_t bytes = 0;
        std::uint64_t garbled = 0;
    };
    [[nodiscard]] const Crossed& crossed() const {
        return crossed_;
    }

private:
    template <typename Message> struct Crossing {
        std::uint64_t due = 0;
        Message message;
    };

    // When something sent now arrives, and whether it is lost.
    [[nodiscard]] std::uint64_t due();
    [[nodiscard]] bool lost();
    // Something as it is once it has been bytes: nothing if it could not
    // be.
    [[nodiscard]] std::optional<host::Asked> as_sent(const host::Asked& asked);
    [[nodiscard]] std::optional<host::Told> as_sent(host::Told told);

    std::shared_ptr<host::Link> host_end_;
    std::shared_ptr<host::Link> client_end_;
    LagSetup setup_;
    std::unique_ptr<host::Reading> reading_;
    Crossed crossed_;
    std::mt19937_64 chance_;
    std::uint64_t now_ = 0;
    // What is on its way each way, in the order it set out; and when the
    // last thing that must stay in order arrives, each way.
    std::vector<Crossing<host::Asked>> asked_;
    std::vector<Crossing<host::Told>> told_;
    std::uint64_t asked_in_order_ = 0;
    std::uint64_t told_in_order_ = 0;
};

} // namespace remote
