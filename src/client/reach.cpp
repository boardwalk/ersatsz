#include "client/reach.h"

#include "client/hosts.h"
#include "client/tape.h"

#include "net/udp.h"
#include "session/ahead.h"
#include "session/carry.h"
#include "session/lag.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>

namespace client {

namespace {

// Keeps ticks a sixtieth of a second apart, for when nothing else does.
class Pacer {
public:
    // Waits until the next tick is due. One that is long overdue is not
    // made up for.
    void wait() {
        std::this_thread::sleep_until(due_);
        due_ = std::max(due_ + kTick, Clock::now() - (10 * kTick));
    }

    static constexpr std::chrono::nanoseconds kTick{1'000'000'000 / game::kTicksPerSecond};

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point due_ = Clock::now();
};

// The player's own keys, kept in their folder if they have one.
net::KeyPair keys_in(const std::optional<std::filesystem::path>& own) {
    return kept_keys(own ? std::optional(*own / "identity.key") : std::nullopt);
}

net::KeyPair keys_of(const Reaching& how) {
    return keys_in(how.own);
}

// The keys of the hosts that have been met, as they are remembered in the
// player's folder: a line for each, where it was found and its key.
std::filesystem::path hosts_file(const std::filesystem::path& own) {
    return own / "hosts.txt";
}

std::optional<net::Key> met_before(const std::optional<std::filesystem::path>& own,
                                   const std::string& where) {
    if (!own) {
        return std::nullopt;
    }
    std::ifstream in(hosts_file(*own));
    std::string at;
    std::string key;
    while (in >> at >> key) {
        if (at == where) {
            return net::key_of(key);
        }
    }
    return std::nullopt;
}

void remember(const std::optional<std::filesystem::path>& own, const std::string& where,
              const net::Key& key) {
    if (!own) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(*own, error);
    std::ofstream out(hosts_file(*own), std::ios::app);
    out << where << ' ' << net::written(key) << '\n';
}

// Whether something told is only about how the simulation goes, for a
// client that follows it.
bool for_followers(const session::Told& told) {
    return std::holds_alternative<session::Began>(told) ||
           std::holds_alternative<session::Ticked>(told) ||
           std::holds_alternative<session::Dropped>(told);
}

// Puts what has come to a client's end of a link on a tape, if there is
// one, leaving it there to be taken.
void tape_told(std::optional<Tape>& tape, const session::Link& link) {
    if (tape) {
        for (const session::Told& each : link.told) {
            tape->told(each);
        }
    }
}

// Says how each of the client's players looks at the world, on its end of
// a link.
void say_looks(session::Link& link, const std::map<session::Seat, game::Look>& looks) {
    for (const auto& [seat, look] : looks) {
        link.asked.emplace_back(session::Looked{.seat = seat, .look = look});
    }
}

// A host right here: the stage draws from the host's own simulation, as it
// stands, and what it asks the host hears at once. To be recorded, it
// follows the simulation as a client some way off does, for what such a
// client is told to be there to keep; none of that reaches the stage.
class Near final : public Reach {
public:
    Near(std::unique_ptr<session::Server> host, std::unique_ptr<net::Udp> open, const Reaching& how)
        : host_(std::move(host)), keys_(keys_of(how)) {
        if (how.taped) {
            tape_.emplace();
            host_->link()->asked.emplace_back(session::Follow{.again = false});
            host_->hear();
        }
        const bool pace = how.pace;
        if (open) {
            others_.emplace(*host_, std::move(open), std::random_device()(), keys_);
            if (pace) {
                pacer_.emplace();
            }
        }
    }

    void ask(const session::Asked& asked) override {
        host_->link()->asked.push_back(asked);
        host_->hear();
    }

    [[nodiscard]] std::vector<session::Told> told() override {
        take();
        return std::exchange(taken_, {});
    }

    void tick(const std::map<session::Seat, game::Input>& asked,
              const std::map<session::Seat, game::Look>& looks) override {
        if (tape_) {
            tape_->begin_tick();
        }
        for (const auto& [seat, input] : asked) {
            host_->link()->asked.emplace_back(
                session::Input{.seat = seat, .input = input, .tick = 0});
        }
        say_looks(*host_->link(), looks);
        if (pacer_) {
            pacer_->wait();
        }
        if (others_) {
            others_->receive();
        }
        host_->tick();
        if (others_) {
            others_->send();
        }
        // What the tick left told is the tick's, on a tape.
        take();
        if (tape_) {
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> taped() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    [[nodiscard]] const game::Simulation& simulation() const override {
        return host_->simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        if (!others_) {
            return {};
        }
        return {"host: " + std::to_string(others_->clients()) + " other clients"};
    }

    [[nodiscard]] std::optional<net::Key> host_key() const override {
        return keys_.shown;
    }

private:
    // Takes what the host has told off the link: all of it onto the tape,
    // if there is one, and all but how the simulation goes for the stage.
    void take() {
        std::deque<session::Told>& from = host_->link()->told;
        tape_told(tape_, *host_->link());
        for (session::Told& each : from) {
            if (!for_followers(each)) {
                taken_.push_back(std::move(each));
            }
        }
        from.clear();
    }

    std::unique_ptr<session::Server> host_;
    // The host's own keys: what clients on other machines know it by.
    net::KeyPair keys_;
    // What is kept for a recording, if one is being made; and what has
    // been told for the stage and not taken yet.
    std::optional<Tape> tape_;
    std::vector<session::Told> taken_;
    // The clients on other machines, if they are let in; and what keeps
    // time for them, if nothing else does.
    std::optional<session::Hosting> others_;
    std::optional<Pacer> pacer_;
};

// A host made out to be some way off: the client has a link with a made-up
// way to it, and draws from a simulation of its own that looks ahead of
// the host's. The host is still in this program, and takes a tick each
// time the client does.
class Far final : public Reach {
public:
    Far(std::unique_ptr<session::Server> host, const Away& away, std::unique_ptr<net::Udp> open,
        const Reaching& how)
        : host_(std::move(host)), tape_(how.taped ? std::optional(Tape()) : std::nullopt),
          lag_(host_->connect(true),
               {
                   .delay = away.delay,
                   .jitter = away.jitter,
                   .loss = away.loss,
                   .seed = 1,
               },
               std::make_unique<session::Reading>(away.map)),
          ahead_(lag_.link()), keys_(keys_of(how)) {
        if (open) {
            others_.emplace(*host_, std::move(open), std::random_device()(), keys_);
            if (how.pace) {
                pacer_.emplace();
            }
        }
        // Until the host has said how things stand, which takes the way
        // there and back.
        constexpr int kLongest = 600;
        for (int tick = 0; tick < kLongest && ahead_.simulation() == nullptr; ++tick) {
            this->tick({}, {});
        }
    }

    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }

    void ask(const session::Asked& asked) override {
        lag_.link()->asked.push_back(asked);
    }

    [[nodiscard]] std::vector<session::Told> told() override {
        return std::exchange(told_, {});
    }

    void tick(const std::map<session::Seat, game::Input>& asked,
              const std::map<session::Seat, game::Look>& looks) override {
        if (tape_) {
            tape_->begin_tick();
        }
        tape_told(tape_, *lag_.link());
        std::vector<session::Told> heard = ahead_.hear();
        std::ranges::move(heard, std::back_inserter(told_));
        say_looks(*lag_.link(), looks);
        ahead_.tick(asked);
        lag_.advance();
        if (pacer_) {
            pacer_->wait();
        }
        if (others_) {
            others_->receive();
        }
        host_->tick();
        if (others_) {
            others_->send();
        }
        if (tape_) {
            tape_->looked_ahead(asked, looks);
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> taped() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    [[nodiscard]] const game::Simulation& simulation() const override {
        return *ahead_.simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        const session::AheadStats stats = ahead_.stats();
        std::array<char, 96> line{};
        std::snprintf(line.data(), line.size(),
                      "host: %llu ticks ahead of it, went back %llu times",
                      static_cast<unsigned long long>(stats.ahead - host_->simulation().tick()),
                      static_cast<unsigned long long>(stats.wrong));
        std::vector<std::string> status = {line.data()};
        if (stats.apart > 0) {
            status.push_back("host: " + std::to_string(stats.apart) + " ticks came out wrong");
        }
        if (lag_.crossed().garbled > 0) {
            status.push_back("host: " + std::to_string(lag_.crossed().garbled) +
                             " things could not be sent");
        }
        return status;
    }

    [[nodiscard]] std::optional<net::Key> host_key() const override {
        return keys_.shown;
    }

private:
    std::unique_ptr<session::Server> host_;
    // What is kept for a recording, if one is being made.
    std::optional<Tape> tape_;
    session::Lag lag_;
    session::Ahead ahead_;
    // The host's own keys: what clients on other machines know it by.
    net::KeyPair keys_;
    std::optional<session::Hosting> others_;
    std::optional<Pacer> pacer_;
    // What has been told for the stage and not taken yet.
    std::vector<session::Told> told_;
};

// A host on another machine, or in another program: all the client has of
// it comes over the transport, and it draws from a simulation of its own
// that looks ahead of the host's.
class Joined final : public Reach {
public:
    Joined(std::unique_ptr<net::Udp> socket, const net::Address& host, const JoinSetup& setup)
        : where_(setup.host + ":" + std::to_string(setup.port)),
          expected_(met_before(setup.own, where_)),
          tape_(setup.taped ? std::optional(Tape()) : std::nullopt),
          joining_(std::move(socket), host, setup.map, std::random_device()(), keys_in(setup.own),
                   expected_),
          ahead_(joining_.link()), pace_(setup.pace) {}

    // One tick of finding the host: until it has said how things stand; or
    // will not; or has not answered for the ten seconds it is given, and a
    // little over. False once that is over, either way.
    [[nodiscard]] bool find(const JoinSetup& setup) {
        constexpr int kLongest = 660;
        if (phase_ != Phase::Finding) {
            return false;
        }
        tick({}, {});
        waited_ += 1;
        if (begun()) {
            // A host met for the first time is the one this place means
            // from now on.
            if (!expected_ && joining_.host_key()) {
                remember(setup.own, where_, *joining_.host_key());
            }
            phase_ = Phase::Found;
        } else if (over() || waited_ > kLongest) {
            why_ = why_not();
            phase_ = Phase::Failed;
        }
        return phase_ == Phase::Finding;
    }
    [[nodiscard]] bool found() const {
        return phase_ == Phase::Found;
    }
    // Why it came to nothing, if it did.
    [[nodiscard]] const std::string& why() const {
        return why_;
    }

    // What was asked last goes before the goodbye.
    ~Joined() override {
        try {
            joining_.send();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "ersatsz: the host was not told the last: %s\n", error.what());
        }
    }
    Joined(const Joined&) = delete;
    Joined& operator=(const Joined&) = delete;
    Joined(Joined&&) = delete;
    Joined& operator=(Joined&&) = delete;

    // Whether there is a simulation to draw from.
    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }
    [[nodiscard]] bool runs_host() const override {
        return false;
    }
    [[nodiscard]] std::optional<net::Key> host_key() const override {
        return joining_.host_key();
    }
    // Why there is no playing with the host, if there is not.
    [[nodiscard]] const char* why_not() const {
        switch (joining_.refused()) {
        case net::Refusal::Protocol:
        case net::Refusal::Build:
            return "the server is another build of the game";
        case net::Refusal::Full:
            return "the server is full";
        case net::Refusal::Stranger:
            return "the server there is not the one met before: it has another key. If that is "
                   "as it should be, take its line out of hosts.txt in the game's own folder";
        case net::Refusal::None:
            break;
        }
        return joining_.gone() ? "the server does not answer"
                               : "the server did not say how the world stands";
    }

    void ask(const session::Asked& asked) override {
        joining_.link()->asked.push_back(asked);
    }

    [[nodiscard]] std::vector<session::Told> told() override {
        return std::exchange(told_, {});
    }

    void tick(const std::map<session::Seat, game::Input>& asked,
              const std::map<session::Seat, game::Look>& looks) override {
        if (pace_) {
            pacer_.wait();
        }
        if (tape_) {
            tape_->begin_tick();
        }
        joining_.receive();
        tape_told(tape_, *joining_.link());
        std::vector<session::Told> heard = ahead_.hear();
        std::ranges::move(heard, std::back_inserter(told_));
        say_looks(*joining_.link(), looks);
        ahead_.tick(asked);
        joining_.send();
        if (tape_) {
            tape_->looked_ahead(asked, looks);
            tape_->end_tick();
        }
    }

    [[nodiscard]] std::optional<std::string> taped() override {
        return tape_ ? std::optional(tape_->take()) : std::nullopt;
    }

    void wait() override {
        if (!pace_) {
            std::this_thread::sleep_for(Pacer::kTick);
        }
    }

    [[nodiscard]] const game::Simulation& simulation() const override {
        return *ahead_.simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        const session::AheadStats stats = ahead_.stats();
        std::array<char, 96> line{};
        std::snprintf(line.data(), line.size(),
                      "host: %llu ticks ahead of what it has told, went back %llu times",
                      static_cast<unsigned long long>(stats.ahead - stats.told),
                      static_cast<unsigned long long>(stats.wrong));
        std::vector<std::string> status = {line.data()};
        if (joining_.gone()) {
            status.emplace_back("host: not heard from");
        }
        if (stats.apart > 0) {
            status.push_back("host: " + std::to_string(stats.apart) + " ticks came out wrong");
        }
        if (joining_.garbled() > 0) {
            status.push_back("host: " + std::to_string(joining_.garbled()) +
                             " things could not be read");
        }
        return status;
    }

private:
    [[nodiscard]] bool over() const {
        return joining_.refused() != net::Refusal::None || joining_.gone();
    }

    // How far finding the host has got; how many ticks the host has been
    // waited for; and why it came to nothing, if it did.
    enum class Phase : std::uint8_t { Finding, Found, Failed };
    Phase phase_ = Phase::Finding;
    int waited_ = 0;
    std::string why_;
    // Where the host was asked for, as it is remembered, and the key it had
    // when it was met before, if it was.
    std::string where_;
    std::optional<net::Key> expected_;
    // The simulations use the physics engine, and there is no host here to
    // have set it up.
    game::Runtime runtime_;
    // What is kept for a recording, if one is being made.
    std::optional<Tape> tape_;
    session::Joining joining_;
    session::Ahead ahead_;
    bool pace_;
    Pacer pacer_;
    std::vector<session::Told> told_;
};

// A recording being played: there is no host, only what one told, as the
// recording kept it. It is put on the client's end of a link in the order
// it came, tick by tick, and the client's simulation follows it as it
// followed the host; where the client looked ahead of the host, it looks
// ahead again with what its players asked then. What is asked now goes
// nowhere.
class Replayed final : public Reach {
public:
    Replayed(std::string_view before, const std::string& map)
        : reading_(map), link_(std::make_shared<session::Link>()), ahead_(link_) {
        play(before);
        catch_up();
    }

    // Whether there is a simulation to draw from.
    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }

    void ask(const session::Asked& /*asked*/) override {}

    [[nodiscard]] std::vector<session::Told> told() override {
        between_ticks();
        return std::exchange(told_, {});
    }

    // The next tick that was kept, if there is one in the frame.
    void tick(const std::map<session::Seat, game::Input>& /*asked*/,
              const std::map<session::Seat, game::Look>& /*looks*/) override {
        between_ticks();
        if (!kept_.empty()) {
            a_tick();
        }
    }

    [[nodiscard]] const game::Simulation& simulation() const override {
        return *ahead_.simulation();
    }

    // How a character's player looked: one of the client's own as they
    // said when they asked, where the client looked ahead, since what
    // came back from the host came later; and any other as the host told.
    [[nodiscard]] std::optional<game::Look> look_of(game::Entity character) const override {
        if (const auto seat = seats_.find(character); seat != seats_.end()) {
            if (const auto said = said_.find(seat->second); said != said_.end()) {
                return said->second;
            }
        }
        const auto told = ahead_.looks().find(character);
        return told == ahead_.looks().end() ? std::nullopt : std::optional(told->second);
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        std::vector<std::string> status;
        if (const std::uint64_t apart = ahead_.stats().apart; apart > 0) {
            status.push_back("recording: " + std::to_string(apart) +
                             " ticks came out other than as they did");
        }
        if (garbled_) {
            status.emplace_back("recording: not all of it could be read");
        }
        return status;
    }

    [[nodiscard]] bool astray() const override {
        return garbled_ || ahead_.stats().apart > 0;
    }

    // A frame's worth: whatever is left of the frame before is played
    // first, so that each frame begins where it began.
    void play(std::string_view taped) override {
        catch_up();
        if (!read_tape(taped, reading_, kept_) && !std::exchange(garbled_, true)) {
            std::fprintf(stderr, "ersatsz: not all of the recording could be read\n");
        }
    }

private:
    // Takes what the host told into the client's simulations, and keeps
    // the rest for the stage.
    void hear() {
        std::vector<session::Told> heard = ahead_.hear();
        for (const session::Told& each : heard) {
            if (const auto* seated = std::get_if<session::Seated>(&each)) {
                seats_[seated->entity] = seated->seat;
            }
        }
        std::ranges::move(heard, std::back_inserter(told_));
        link_->asked.clear();
    }

    // What came between two ticks: answers to what the stage asked.
    void between_ticks() {
        bool any = false;
        while (!kept_.empty() && !std::holds_alternative<TapeBegin>(kept_.front())) {
            if (TapeTold* told = std::get_if<TapeTold>(&kept_.front())) {
                link_->told.push_back(std::move(told->told));
                any = true;
            }
            kept_.pop_front();
        }
        if (any) {
            hear();
        }
    }

    // One tick, from where it began to where it ended.
    void a_tick() {
        kept_.pop_front();
        while (!kept_.empty()) {
            TapeItem item = std::move(kept_.front());
            kept_.pop_front();
            if (TapeTold* told = std::get_if<TapeTold>(&item)) {
                link_->told.push_back(std::move(told->told));
            } else if (const TapeAhead* ahead = std::get_if<TapeAhead>(&item)) {
                hear();
                ahead_.tick(ahead->asked);
                for (const auto& [seat, look] : ahead->looks) {
                    said_[seat] = look;
                }
            } else if (std::holds_alternative<TapeEnd>(item)) {
                break;
            }
        }
        hear();
    }

    // Everything kept that has not been played.
    void catch_up() {
        while (!kept_.empty()) {
            between_ticks();
            if (!kept_.empty()) {
                a_tick();
            }
        }
    }

    // The simulations use the physics engine, and there is no host here to
    // have set it up.
    game::Runtime runtime_;
    session::Reading reading_;
    std::shared_ptr<session::Link> link_;
    session::Ahead ahead_;
    // What was kept and has not been played; what has been told for the
    // stage and not taken; and whether some of it could not be read.
    std::deque<TapeItem> kept_;
    std::vector<session::Told> told_;
    bool garbled_ = false;
    // Which seat each of the client's own characters was played from, and
    // how the player in each seat last said they looked at the world.
    std::map<game::Entity, session::Seat> seats_;
    std::map<session::Seat, game::Look> said_;
};

} // namespace

std::unique_ptr<Reach> reach_replayed(std::string_view before, const std::string& map) {
    auto replayed = std::make_unique<Replayed>(before, map);
    if (!replayed->begun()) {
        std::fprintf(stderr, "ersatsz: the recording does not say how the world stood\n");
        return nullptr;
    }
    return replayed;
}

std::unique_ptr<Reach> reach_to(std::unique_ptr<session::Server> host, const Reaching& how) {
    // The socket others find the host on, if they are let in.
    std::unique_ptr<net::Udp> open;
    if (how.open) {
        open = listen_on(*how.open);
        if (!open) {
            return nullptr;
        }
    }
    if (!how.away) {
        return std::make_unique<Near>(std::move(host), std::move(open), how);
    }
    auto far = std::make_unique<Far>(std::move(host), *how.away, std::move(open), how);
    if (!far->begun()) {
        std::fprintf(stderr, "ersatsz: the host did not say how the world stands\n");
        return nullptr;
    }
    return far;
}

namespace {

// A host being found, with what it is found as.
class Search final : public Finding {
public:
    Search(std::unique_ptr<Joined> joined, JoinSetup setup)
        : joined_(std::move(joined)), setup_(std::move(setup)) {}

    [[nodiscard]] bool step() override {
        return joined_ != nullptr && joined_->find(setup_);
    }
    [[nodiscard]] std::string doing() const override {
        return "Connecting";
    }
    [[nodiscard]] std::unique_ptr<Reach> take() override {
        if (joined_ && joined_->found()) {
            return std::move(joined_);
        }
        if (joined_) {
            why_ = joined_->why();
            joined_.reset();
        }
        return nullptr;
    }
    [[nodiscard]] const std::string& why() const override {
        return why_;
    }

private:
    std::unique_ptr<Joined> joined_;
    JoinSetup setup_;
    std::string why_;
};

} // namespace

std::unique_ptr<Finding> find_host(const JoinSetup& setup, std::string& why) {
    const std::optional<net::Address> host = net::address_of(setup.host, setup.port);
    if (!host) {
        why = "there is no machine called " + setup.host + " to be found";
        return nullptr;
    }
    std::string socket_why;
    std::unique_ptr<net::Udp> socket = net::open_udp({.ip = 0, .port = 0}, &socket_why);
    if (!socket) {
        why = "no socket can be had: " + socket_why;
        return nullptr;
    }
    return std::make_unique<Search>(std::make_unique<Joined>(std::move(socket), *host, setup),
                                    setup);
}

std::unique_ptr<Reach> reach_joined(const JoinSetup& setup) {
    std::string why;
    const std::unique_ptr<Finding> finding = find_host(setup, why);
    if (!finding) {
        std::fprintf(stderr, "ersatsz: %s\n", why.c_str());
        return nullptr;
    }
    std::printf("ersatsz: finding the host at %s, port %u\n", setup.host.c_str(),
                unsigned{setup.port});
    std::fflush(stdout);
    // A tick at a time: with a window nothing else keeps time here.
    while (finding->step()) {
        if (!setup.pace) {
            std::this_thread::sleep_for(Pacer::kTick);
        }
    }
    std::unique_ptr<Reach> reach = finding->take();
    if (!reach) {
        std::fprintf(stderr, "ersatsz: %s\n", finding->why().c_str());
    }
    return reach;
}

} // namespace client
