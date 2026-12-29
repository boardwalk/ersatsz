#include "client/host_connection.h"

#include "client/hosts.h"
#include "client/tape.h"
#include "logging/logging.h"

#include "net/udp.h"
#include "session/lag.h"
#include "session/predictor.h"
#include "session/transport.h"
#include "timing/timing.h"
#include "user/servers.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <exception>
#include <expected>
#include <filesystem>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

namespace client {

namespace {

const logging::Tag kLog("client.host_connection");

class Pacer {
public:
    // Drops ticks that are long overdue instead of catching up.
    void wait(timing::TickRate tick_rate) {
        const timing::Duration tick = tick_rate.get_length();
        std::this_thread::sleep_until(due_);
        due_ = std::max(due_ + tick, timing::get_time() - (10 * tick));
    }

private:
    timing::Time due_ = timing::get_time();
};

std::optional<net::KeyPair> load_keys(const std::optional<std::filesystem::path>& user_folder) {
    return load_or_create_keys(user_folder ? std::optional(*user_folder / "identity.key")
                                           : std::nullopt);
}

// Servers do not need to know a client again, so any key will do.
net::KeyPair load_client_keys(const std::optional<std::filesystem::path>& user_folder) {
    const std::optional<net::KeyPair> keys = load_keys(user_folder);
    return keys ? *keys : net::make_key_pair(net::generate_random_key());
}

bool is_simulation_message(const session::HostMessage& told) {
    return std::holds_alternative<session::FollowStarted>(told) ||
           std::holds_alternative<session::SharedUpdate>(told) ||
           std::holds_alternative<session::Lead>(told) ||
           std::holds_alternative<session::FollowStopped>(told);
}

void append_to_tape(std::optional<Tape>& tape, const session::Link& link) {
    if (tape) {
        for (const session::HostMessage& each : link.to_client) {
            tape->add_message(each);
        }
    }
}

// Draws straight from the host's simulation. When recording it also follows
// the host as a remote client would, to get the messages to record.
class LocalConnection final : public HostConnection {
public:
    LocalConnection(std::unique_ptr<session::Server> host, std::unique_ptr<net::Udp> socket,
                    const HostOptions& options, const net::KeyPair& keys)
        : host_(std::move(host)), keys_(keys) {
        if (options.record) {
            tape_.emplace();
            host_->get_link()->to_host.emplace_back(session::Follow{.resend = false});
            host_->receive_messages();
        }
        const bool pace = options.keep_time;
        if (socket) {
            remote_clients_.emplace(*host_, std::move(socket), std::random_device()(), keys_);
            if (pace) {
                pacer_.emplace();
            }
        }
    }

    void ask(const session::ClientMessage& asked) override {
        host_->get_link()->to_host.push_back(asked);
        host_->receive_messages();
    }

    [[nodiscard]] std::vector<session::HostMessage> take_messages() override {
        take_link_messages();
        return std::exchange(messages_, {});
    }

    void run_tick(const std::map<session::Seat, game::Input>& asked,
                  const std::map<session::Seat, Look>& looks) override {
        if (tape_) {
            tape_->begin_tick();
        }
        for (const auto& [seat, input] : asked) {
            host_->get_link()->to_host.emplace_back(
                session::Input{.seat = seat, .input = input, .tick = {}});
        }
        if (pacer_) {
            pacer_->wait(host_->get_simulation().get_tick_rate());
        }
        if (remote_clients_) {
            remote_clients_->receive();
        }
        host_->run_tick();
        if (remote_clients_) {
            remote_clients_->send();
        }
        take_link_messages();
        if (tape_) {
            tape_->add_looks(looks);
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    [[nodiscard]] const game::Simulation& get_simulation() const override {
        return host_->get_simulation();
    }

    [[nodiscard]] bool can_slow_down() const override {
        return !remote_clients_;
    }

    [[nodiscard]] std::vector<std::string> get_status() const override {
        if (!remote_clients_) {
            return {};
        }
        return {"host: " + std::to_string(remote_clients_->count_clients()) + " other clients"};
    }

    [[nodiscard]] std::optional<net::Key> get_host_key() const override {
        return keys_.public_key;
    }

private:
    // Records every message, and keeps those meant for the stage.
    void take_link_messages() {
        std::deque<session::HostMessage>& from = host_->get_link()->to_client;
        append_to_tape(tape_, *host_->get_link());
        for (session::HostMessage& each : from) {
            if (!is_simulation_message(each)) {
                messages_.push_back(std::move(each));
            }
        }
        from.clear();
    }

    std::unique_ptr<session::Server> host_;
    net::KeyPair keys_;
    std::optional<Tape> tape_;
    std::vector<session::HostMessage> messages_;
    std::optional<session::HostTransport> remote_clients_;
    std::optional<Pacer> pacer_;
};

int convert_to_ticks(const session::Server& host, double seconds) {
    return static_cast<int>(host.get_simulation().get_tick_rate().convert_to_ticks(seconds));
}

// A local host behind simulated lag. It draws from a prediction, and the host
// ticks once for each client tick.
class LaggedConnection final : public HostConnection {
public:
    LaggedConnection(std::unique_ptr<session::Server> host, const SimulatedLag& away,
                     std::unique_ptr<net::Udp> socket, const HostOptions& options,
                     const net::KeyPair& keys)
        : host_(std::move(host)), tape_(options.record ? std::optional(Tape()) : std::nullopt),
          lag_(host_->connect(true),
               {
                   .delay = convert_to_ticks(*host_, away.delay),
                   .jitter = convert_to_ticks(*host_, away.jitter),
                   .loss = away.loss,
                   .seed = 1,
               },
               std::make_unique<session::MessageReader>(away.map)),
          ahead_(lag_.get_link()), keys_(keys) {
        if (socket) {
            remote_clients_.emplace(*host_, std::move(socket), std::random_device()(), keys_);
            if (options.keep_time) {
                pacer_.emplace();
            }
        }
        // Run until the host's first snapshot has made the round trip.
        constexpr double kMaxSeconds = 10.0;
        const int most = convert_to_ticks(*host_, kMaxSeconds);
        for (int tick = 0; tick < most && ahead_.get_simulation() == nullptr; ++tick) {
            this->run_tick({}, {});
        }
    }

    [[nodiscard]] bool has_simulation() const {
        return ahead_.get_simulation() != nullptr;
    }

    void ask(const session::ClientMessage& asked) override {
        lag_.get_link()->to_host.push_back(asked);
    }

    [[nodiscard]] std::vector<session::HostMessage> take_messages() override {
        return std::exchange(messages_, {});
    }

    void run_tick(const std::map<session::Seat, game::Input>& asked,
                  const std::map<session::Seat, Look>& looks) override {
        if (tape_) {
            tape_->begin_tick();
        }
        append_to_tape(tape_, *lag_.get_link());
        messages_.append_range(std::views::as_rvalue(ahead_.receive_messages()));
        ahead_.run_tick(asked);
        lag_.advance();
        if (pacer_) {
            pacer_->wait(host_->get_simulation().get_tick_rate());
        }
        if (remote_clients_) {
            remote_clients_->receive();
        }
        host_->run_tick();
        if (remote_clients_) {
            remote_clients_->send();
        }
        if (tape_) {
            tape_->add_prediction(asked);
            tape_->add_looks(looks);
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    [[nodiscard]] const game::Simulation& get_simulation() const override {
        return *ahead_.get_simulation();
    }

    [[nodiscard]] bool can_slow_down() const override {
        return !remote_clients_;
    }

    [[nodiscard]] std::vector<std::string> get_status() const override {
        const session::PredictionStats stats = ahead_.get_stats();
        std::array<char, 96> line{};
        std::snprintf(
            line.data(), line.size(), "host: %llu ticks ahead, %llu wrong guesses",
            static_cast<unsigned long long>(stats.predicted - host_->get_simulation().get_tick()),
            static_cast<unsigned long long>(stats.wrong_guesses));
        std::vector<std::string> status = {line.data()};
        if (stats.mismatches > 0) {
            status.push_back("host: " + std::to_string(stats.mismatches) +
                             " ticks differ from the server's, which is a bug");
        }
        if (lag_.get_traffic().unreadable > 0) {
            status.push_back("host: " + std::to_string(lag_.get_traffic().unreadable) +
                             " messages could not be sent");
        }
        return status;
    }

    [[nodiscard]] std::optional<net::Key> get_host_key() const override {
        return keys_.public_key;
    }

private:
    std::unique_ptr<session::Server> host_;
    std::optional<Tape> tape_;
    session::LaggedLink lag_;
    session::Predictor ahead_;
    net::KeyPair keys_;
    std::optional<session::HostTransport> remote_clients_;
    std::optional<Pacer> pacer_;
    std::vector<session::HostMessage> messages_;
};

// A host in another program, drawn from a prediction.
class RemoteConnection final : public HostConnection {
public:
    RemoteConnection(std::unique_ptr<net::Udp> socket, const net::Address& host,
                     const JoinSetup& setup)
        : address_(setup.server.format()),
          known_key_(user::find_known_key(setup.user_folder, address_)),
          tape_(setup.record ? std::optional(Tape()) : std::nullopt),
          joining_(std::move(socket), host, setup.map, std::random_device()(),
                   load_client_keys(setup.user_folder), known_key_),
          ahead_(joining_.get_link()), keep_time_(setup.keep_time) {}

    // Returns false once connected, refused or timed out.
    [[nodiscard]] bool step(const JoinSetup& setup) {
        // A little longer than the transport waits for an answer.
        constexpr double kMaxSeconds = 11.0;
        if (phase_ != Phase::Finding) {
            return false;
        }
        run_tick({}, {});
        waited_ticks_ += 1;
        if (has_simulation()) {
            // Trust the first key seen at an address.
            if (!known_key_ && joining_.get_host_key()) {
                user::save_known_key(setup.user_folder, address_, *joining_.get_host_key());
            }
            phase_ = Phase::Found;
        } else if (is_lost() || waited_ticks_ > timing::TickRate().convert_to_ticks(kMaxSeconds)) {
            error_ = get_failure_reason();
            phase_ = Phase::Failed;
        }
        return phase_ == Phase::Finding;
    }
    [[nodiscard]] bool is_connected() const {
        return phase_ == Phase::Found;
    }
    [[nodiscard]] const std::string& get_error() const {
        return error_;
    }

    // Send the last requests before saying goodbye.
    ~RemoteConnection() override {
        try {
            joining_.send();
        } catch (const std::exception& error) {
            logging::log_error(kLog, "could not send the last requests: {}", error.what());
        }
    }
    RemoteConnection(const RemoteConnection&) = delete;
    RemoteConnection& operator=(const RemoteConnection&) = delete;
    RemoteConnection(RemoteConnection&&) = delete;
    RemoteConnection& operator=(RemoteConnection&&) = delete;

    [[nodiscard]] bool has_simulation() const {
        return ahead_.get_simulation() != nullptr;
    }
    [[nodiscard]] std::optional<net::Key> get_host_key() const override {
        return joining_.get_host_key();
    }
    [[nodiscard]] std::string get_failure_reason() const {
        const std::string_view refusal = user::get_refusal_reason(joining_.get_refusal());
        if (!refusal.empty()) {
            return std::string(refusal);
        }
        return joining_.has_timed_out() ? "the server is not answering"
                                        : "the server did not send its world";
    }

    void ask(const session::ClientMessage& asked) override {
        joining_.get_link()->to_host.push_back(asked);
    }

    [[nodiscard]] std::vector<session::HostMessage> take_messages() override {
        return std::exchange(messages_, {});
    }

    void run_tick(const std::map<session::Seat, game::Input>& asked,
                  const std::map<session::Seat, Look>& looks) override {
        if (keep_time_) {
            pacer_.wait(has_simulation() ? get_tick_rate() : timing::TickRate());
        }
        if (tape_) {
            tape_->begin_tick();
        }
        joining_.receive();
        append_to_tape(tape_, *joining_.get_link());
        messages_.append_range(std::views::as_rvalue(ahead_.receive_messages()));
        ahead_.run_tick(asked);
        if (has_simulation()) {
            joining_.set_tick_rate(get_tick_rate());
        }
        joining_.send();
        if (tape_) {
            tape_->add_prediction(asked);
            tape_->add_looks(looks);
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    void wait_for_tick() override {
        if (!keep_time_) {
            std::this_thread::sleep_for(get_tick_rate().get_length());
        }
    }

    [[nodiscard]] const game::Simulation& get_simulation() const override {
        return *ahead_.get_simulation();
    }

    [[nodiscard]] std::vector<std::string> get_status() const override {
        const session::PredictionStats stats = ahead_.get_stats();
        std::array<char, 96> line{};
        std::snprintf(line.data(), line.size(), "host: %llu ticks ahead, %llu wrong guesses",
                      static_cast<unsigned long long>(stats.predicted - stats.confirmed),
                      static_cast<unsigned long long>(stats.wrong_guesses));
        std::vector<std::string> status = {line.data()};
        if (joining_.has_timed_out()) {
            status.emplace_back("host: not responding");
        }
        if (stats.mismatches > 0) {
            status.push_back("host: " + std::to_string(stats.mismatches) +
                             " ticks differ from the server's, which is a bug");
        }
        if (joining_.count_unreadable() > 0) {
            status.push_back("host: " + std::to_string(joining_.count_unreadable()) +
                             " messages could not be read");
        }
        return status;
    }

private:
    [[nodiscard]] bool is_lost() const {
        return joining_.get_refusal() != net::Refusal::None || joining_.has_timed_out();
    }

    enum class Phase : std::uint8_t { Finding, Found, Failed };
    Phase phase_ = Phase::Finding;
    std::uint64_t waited_ticks_ = 0;
    std::string error_;
    std::string address_;
    std::optional<net::Key> known_key_;
    // Initializes the physics engine, which a local host would have done.
    game::Runtime runtime_;
    std::optional<Tape> tape_;
    session::ClientTransport joining_;
    session::Predictor ahead_;
    bool keep_time_;
    Pacer pacer_;
    std::vector<session::HostMessage> messages_;
};

// Feeds a recording's messages to the client's simulation, and repeats its
// predictions. Requests are ignored.
class ReplayConnection final : public HostConnection {
public:
    ReplayConnection(std::string_view initial_tape, const std::string& map)
        : reading_(map), link_(std::make_shared<session::Link>()), ahead_(link_) {
        replay_frame(initial_tape);
        play_remaining();
    }

    [[nodiscard]] bool has_simulation() const {
        return ahead_.get_simulation() != nullptr;
    }

    void ask(const session::ClientMessage& /*asked*/) override {}

    [[nodiscard]] std::vector<session::HostMessage> take_messages() override {
        play_between_ticks();
        return std::exchange(messages_, {});
    }

    void run_tick(const std::map<session::Seat, game::Input>& /*asked*/,
                  const std::map<session::Seat, Look>& /*looks*/) override {
        play_between_ticks();
        if (!queue_.empty()) {
            play_tick();
        }
    }

    [[nodiscard]] const game::Simulation& get_simulation() const override {
        return *ahead_.get_simulation();
    }

    // Only the recorder's own players have one.
    [[nodiscard]] std::optional<Look> find_look(game::Entity character) const override {
        if (const auto seat = seats_.find(character); seat != seats_.end()) {
            if (const auto said = recorded_looks_.find(seat->second);
                said != recorded_looks_.end()) {
                return said->second;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string> get_status() const override {
        std::vector<std::string> status;
        if (const std::uint64_t apart = ahead_.get_stats().mismatches; apart > 0) {
            status.push_back("recording: " + std::to_string(apart) + " ticks came out differently");
        }
        if (unreadable_) {
            status.emplace_back("recording: part of it could not be read");
        }
        return status;
    }

    [[nodiscard]] bool has_diverged() const override {
        return unreadable_ || ahead_.get_stats().mismatches > 0;
    }

    // Finish the previous frame first, so that each starts where it was
    // recorded.
    void replay_frame(std::string_view tape) override {
        play_remaining();
        if (!read_tape(tape, reading_, queue_) && !std::exchange(unreadable_, true)) {
            logging::log_error(kLog, "part of the recording could not be read");
        }
    }

private:
    void process_messages() {
        std::vector<session::HostMessage> messages = ahead_.receive_messages();
        for (const session::HostMessage& each : messages) {
            if (const auto* seated = std::get_if<session::SeatAssigned>(&each)) {
                seats_[seated->entity] = seated->seat;
            }
        }
        messages_.append_range(std::views::as_rvalue(messages));
        link_->to_host.clear();
    }

    void play_between_ticks() {
        bool any = false;
        while (!queue_.empty() && !std::holds_alternative<TapeBegin>(queue_.front())) {
            if (TapeMessage* told = std::get_if<TapeMessage>(&queue_.front())) {
                link_->to_client.push_back(std::move(told->message));
                any = true;
            }
            queue_.pop_front();
        }
        if (any) {
            process_messages();
        }
    }

    void play_tick() {
        queue_.pop_front();
        while (!queue_.empty()) {
            TapeItem item = std::move(queue_.front());
            queue_.pop_front();
            if (TapeMessage* told = std::get_if<TapeMessage>(&item)) {
                link_->to_client.push_back(std::move(told->message));
            } else if (const TapePrediction* ahead = std::get_if<TapePrediction>(&item)) {
                process_messages();
                ahead_.run_tick(ahead->inputs);
            } else if (const TapeLooks* looked = std::get_if<TapeLooks>(&item)) {
                for (const auto& [seat, look] : looked->looks) {
                    recorded_looks_[seat] = look;
                }
            } else if (std::holds_alternative<TapeEnd>(item)) {
                break;
            }
        }
        process_messages();
    }

    void play_remaining() {
        while (!queue_.empty()) {
            play_between_ticks();
            if (!queue_.empty()) {
                play_tick();
            }
        }
    }

    // Initializes the physics engine, as there is no host to do so.
    game::Runtime runtime_;
    session::MessageReader reading_;
    std::shared_ptr<session::Link> link_;
    session::Predictor ahead_;
    std::deque<TapeItem> queue_;
    std::vector<session::HostMessage> messages_;
    bool unreadable_ = false;
    // Seats of the client's user_folder characters.
    std::map<game::Entity, session::Seat> seats_;
    std::map<session::Seat, Look> recorded_looks_;
};

} // namespace

std::unique_ptr<HostConnection> create_replay_connection(std::string_view initial_tape,
                                                         const std::string& map) {
    auto replayed = std::make_unique<ReplayConnection>(initial_tape, map);
    if (!replayed->has_simulation()) {
        logging::log_error(kLog, "the recording does not contain a world");
        return nullptr;
    }
    return replayed;
}

std::unique_ptr<HostConnection> connect_to_local_host(std::unique_ptr<session::Server> host,
                                                      const HostOptions& options) {
    const std::optional<net::KeyPair> keys = load_keys(options.user_folder);
    if (!keys) {
        return nullptr;
    }
    std::unique_ptr<net::Udp> socket;
    if (options.listen) {
        socket = listen_on(*options.listen);
        if (!socket) {
            return nullptr;
        }
    }
    if (!options.lag) {
        return std::make_unique<LocalConnection>(std::move(host), std::move(socket), options,
                                                 *keys);
    }
    auto far = std::make_unique<LaggedConnection>(std::move(host), *options.lag, std::move(socket),
                                                  options, *keys);
    if (!far->has_simulation()) {
        logging::log_error(kLog, "the host did not send its world");
        return nullptr;
    }
    return far;
}

namespace {

class RemoteAttempt final : public ConnectionAttempt {
public:
    RemoteAttempt(std::unique_ptr<RemoteConnection> joined, JoinSetup setup)
        : connection_(std::move(joined)), setup_(std::move(setup)) {}

    [[nodiscard]] bool step() override {
        return connection_ != nullptr && connection_->step(setup_);
    }
    [[nodiscard]] std::string get_description() const override {
        return "Connecting";
    }
    [[nodiscard]] std::unique_ptr<HostConnection> take_connection() override {
        if (connection_ && connection_->is_connected()) {
            return std::move(connection_);
        }
        if (connection_) {
            error_ = connection_->get_error();
            connection_.reset();
        }
        return nullptr;
    }
    [[nodiscard]] const std::string& get_error() const override {
        return error_;
    }

private:
    std::unique_ptr<RemoteConnection> connection_;
    JoinSetup setup_;
    std::string error_;
};

} // namespace

std::expected<std::unique_ptr<ConnectionAttempt>, std::string>
start_connecting(const JoinSetup& setup) {
    const std::optional<net::Address> host =
        net::find_address(setup.server.host, setup.server.port);
    if (!host) {
        return std::unexpected("could not find a machine called " + setup.server.host);
    }
    std::expected<std::unique_ptr<net::Udp>, std::string> socket =
        net::open_udp({.ip = 0, .port = 0});
    if (!socket) {
        return std::unexpected("could not open a socket: " + socket.error());
    }
    return std::make_unique<RemoteAttempt>(
        std::make_unique<RemoteConnection>(std::move(*socket), *host, setup), setup);
}

std::unique_ptr<HostConnection> connect_to_remote_host(const JoinSetup& setup) {
    const auto started = start_connecting(setup);
    if (!started) {
        logging::log_error(kLog, "{}", started.error());
        return nullptr;
    }
    const std::unique_ptr<ConnectionAttempt>& finding = *started;
    logging::log_info(kLog, "connecting to {}, port {}", setup.server.host, setup.server.port);
    while (finding->step()) {
        if (!setup.keep_time) {
            std::this_thread::sleep_for(timing::TickRate().get_length());
        }
    }
    std::unique_ptr<HostConnection> reach = finding->take_connection();
    if (!reach) {
        logging::log_error(kLog, "{}", finding->get_error());
    }
    return reach;
}

} // namespace client
