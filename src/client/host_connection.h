#pragma once

#include "client/look.h"
#include "client/stage.h"
#include "net/noise.h"
#include "session/server.h"

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace client {

// A stage's connection to its host, and the simulation to draw from.
class HostConnection {
public:
    HostConnection() = default;
    virtual ~HostConnection() = default;
    HostConnection(const HostConnection&) = delete;
    HostConnection& operator=(const HostConnection&) = delete;
    HostConnection(HostConnection&&) = delete;
    HostConnection& operator=(HostConnection&&) = delete;

    virtual void ask(const session::ClientMessage& asked) = 0;

    // Excludes messages that only advance the simulation.
    [[nodiscard]] virtual std::vector<session::HostMessage> take_messages() = 0;

    // The looks are only recorded. The host is not told them.
    virtual void run_tick(const std::map<session::Seat, game::Input>& asked,
                          const std::map<session::Seat, Look>& looks) = 0;

    // Only known when replaying a recording.
    [[nodiscard]] virtual std::optional<Look> find_look(game::Entity /*character*/) const {
        return std::nullopt;
    }

    // The host proved that it owns this key. Unset when replaying.
    [[nodiscard]] virtual std::optional<net::Key> get_host_key() const {
        return std::nullopt;
    }

    // For the player, or empty while there is a connection.
    [[nodiscard]] virtual std::string get_loss_reason() const {
        return {};
    }

    // Other machines need the host to keep time.
    [[nodiscard]] virtual bool can_slow_down() const {
        return false;
    }

    virtual void wait_for_tick() {}

    [[nodiscard]] timing::TickRate get_tick_rate() const {
        return get_simulation().get_tick_rate();
    }

    // The host's own simulation, or the client's prediction of a remote one.
    [[nodiscard]] virtual const game::Simulation& get_simulation() const = 0;

    [[nodiscard]] virtual std::vector<std::string> get_status() const = 0;

    // Returns what was recorded since the last call.
    [[nodiscard]] virtual std::optional<std::string> take_tape() {
        return std::nullopt;
    }

    virtual void replay_frame(std::string_view /*tape*/) {}

    [[nodiscard]] virtual bool has_diverged() const {
        return false;
    }
};

// On failure, this and the functions below return nothing and log the reason.
[[nodiscard]] std::unique_ptr<HostConnection>
connect_to_local_host(std::unique_ptr<session::Server> host, const HostOptions& options);

// Connects one step at a time, so that the caller can keep drawing.
class ConnectionAttempt {
public:
    ConnectionAttempt() = default;
    virtual ~ConnectionAttempt() = default;
    ConnectionAttempt(const ConnectionAttempt&) = delete;
    ConnectionAttempt& operator=(const ConnectionAttempt&) = delete;
    ConnectionAttempt(ConnectionAttempt&&) = delete;
    ConnectionAttempt& operator=(ConnectionAttempt&&) = delete;

    // Returns false once finished, whether or not it connected.
    [[nodiscard]] virtual bool step() = 0;
    [[nodiscard]] virtual std::string get_description() const = 0;
    // Returns nothing if the attempt failed; see get_error.
    [[nodiscard]] virtual std::unique_ptr<HostConnection> take_connection() = 0;
    [[nodiscard]] virtual const std::string& get_error() const = 0;
};

// On failure, returns the reason.
[[nodiscard]] std::expected<std::unique_ptr<ConnectionAttempt>, std::string>
start_connecting(const JoinSetup& setup);

// Blocks until connected.
[[nodiscard]] std::unique_ptr<HostConnection> connect_to_remote_host(const JoinSetup& setup);

// `initial_tape` is the tape from before the first frame.
[[nodiscard]] std::unique_ptr<HostConnection>
create_replay_connection(std::string_view initial_tape, const std::string& map);

} // namespace client
