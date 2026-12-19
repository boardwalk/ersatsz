#include "client/reach.h"

#include "client/hosts.h"

#include "net/udp.h"
#include "physics/runtime.h"
#include "remote/ahead.h"
#include "remote/carry.h"
#include "remote/lag.h"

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

    static constexpr std::chrono::nanoseconds kTick{1'000'000'000 / sim::kTicksPerSecond};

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

// A host right here: the stage draws from the host's own simulation, as it
// stands, and what it asks the host hears at once.
class Near final : public Reach {
public:
    Near(std::unique_ptr<host::Host> host, std::unique_ptr<net::Udp> open, const Reaching& how)
        : host_(std::move(host)) {
        const bool pace = how.pace;
        if (open) {
            others_.emplace(*host_, std::move(open), std::random_device()(), keys_of(how));
            if (pace) {
                pacer_.emplace();
            }
        }
    }

    [[nodiscard]] bool goes_on() const override {
        return others_.has_value();
    }

    void ask(const host::Asked& asked) override {
        host_->link()->asked.push_back(asked);
        host_->hear();
    }

    [[nodiscard]] std::vector<host::Told> told() override {
        std::deque<host::Told>& from = host_->link()->told;
        std::vector<host::Told> all(std::make_move_iterator(from.begin()),
                                    std::make_move_iterator(from.end()));
        from.clear();
        return all;
    }

    void tick(const std::map<host::Seat, sim::Input>& asked) override {
        for (const auto& [seat, input] : asked) {
            host_->link()->asked.emplace_back(host::Input{.seat = seat, .input = input, .tick = 0});
        }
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
    }

    [[nodiscard]] const sim::Simulation& simulation() const override {
        return host_->simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        if (!others_) {
            return {};
        }
        return {"host: " + std::to_string(others_->clients()) + " other clients"};
    }

private:
    std::unique_ptr<host::Host> host_;
    // The clients on other machines, if they are let in; and what keeps
    // time for them, if nothing else does.
    std::optional<remote::Hosting> others_;
    std::optional<Pacer> pacer_;
};

// A host made out to be some way off: the client has a link with a made-up
// way to it, and draws from a simulation of its own that looks ahead of
// the host's. The host is still in this program, and takes a tick each
// time the client does.
class Far final : public Reach {
public:
    Far(std::unique_ptr<host::Host> host, const Away& away, std::unique_ptr<net::Udp> open,
        const Reaching& how)
        : host_(std::move(host)), lag_(host_->connect(),
                                       {
                                           .delay = away.delay,
                                           .jitter = away.jitter,
                                           .loss = away.loss,
                                           .seed = 1,
                                       },
                                       std::make_unique<host::Reading>(away.map)),
          ahead_(lag_.link()) {
        if (open) {
            others_.emplace(*host_, std::move(open), std::random_device()(), keys_of(how));
            if (how.pace) {
                pacer_.emplace();
            }
        }
        // Until the host has said how things stand, which takes the way
        // there and back.
        constexpr int kLongest = 600;
        for (int tick = 0; tick < kLongest && ahead_.simulation() == nullptr; ++tick) {
            this->tick({});
        }
    }

    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }

    [[nodiscard]] bool goes_on() const override {
        return true;
    }

    void ask(const host::Asked& asked) override {
        lag_.link()->asked.push_back(asked);
    }

    [[nodiscard]] std::vector<host::Told> told() override {
        return std::exchange(told_, {});
    }

    void tick(const std::map<host::Seat, sim::Input>& asked) override {
        std::vector<host::Told> heard = ahead_.hear();
        std::ranges::move(heard, std::back_inserter(told_));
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
    }

    [[nodiscard]] const sim::Simulation& simulation() const override {
        return *ahead_.simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        const remote::AheadStats stats = ahead_.stats();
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

private:
    std::unique_ptr<host::Host> host_;
    remote::Lag lag_;
    remote::Ahead ahead_;
    std::optional<remote::Hosting> others_;
    std::optional<Pacer> pacer_;
    // What has been told for the stage and not taken yet.
    std::vector<host::Told> told_;
};

// A host on another machine, or in another program: all the client has of
// it comes over the transport, and it draws from a simulation of its own
// that looks ahead of the host's.
class Joined final : public Reach {
public:
    Joined(std::unique_ptr<net::Udp> socket, const net::Address& host, const JoinSetup& setup)
        : where_(setup.host + ":" + std::to_string(setup.port)),
          expected_(met_before(setup.own, where_)),
          joining_(std::move(socket), host, setup.map, std::random_device()(), keys_in(setup.own),
                   expected_),
          ahead_(joining_.link()), pace_(setup.pace) {
        // Until the host has said how things stand, or will not, or has
        // not answered for the ten seconds it is given, and a little over.
        constexpr int kLongest = 660;
        for (int tick = 0; tick < kLongest && !begun() && !over(); ++tick) {
            this->tick({});
            wait();
        }
        // A host met for the first time is the one this place means from
        // now on.
        if (begun() && !expected_ && joining_.host_key()) {
            remember(setup.own, where_, *joining_.host_key());
        }
    }

    // What was asked last goes before the goodbye: where a character that
    // is flying is to be put down, for one.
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

    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }
    // Why there is no playing with the host, if there is not.
    [[nodiscard]] const char* why_not() const {
        switch (joining_.refused()) {
        case net::Refusal::Protocol:
        case net::Refusal::Build:
            return "the host is another build of the game";
        case net::Refusal::Full:
            return "the host has as many clients as it takes";
        case net::Refusal::Stranger:
            return "the host there is not the one met before: it has another key. If that is "
                   "as it should be, take its line out of hosts.txt in the game's own folder";
        case net::Refusal::None:
            break;
        }
        return joining_.gone() ? "the host does not answer"
                               : "the host did not say how the world stands";
    }

    [[nodiscard]] bool goes_on() const override {
        return true;
    }

    void ask(const host::Asked& asked) override {
        joining_.link()->asked.push_back(asked);
    }

    [[nodiscard]] std::vector<host::Told> told() override {
        return std::exchange(told_, {});
    }

    void tick(const std::map<host::Seat, sim::Input>& asked) override {
        if (pace_) {
            pacer_.wait();
        }
        joining_.receive();
        std::vector<host::Told> heard = ahead_.hear();
        std::ranges::move(heard, std::back_inserter(told_));
        ahead_.tick(asked);
        joining_.send();
    }

    void wait() override {
        if (!pace_) {
            std::this_thread::sleep_for(Pacer::kTick);
        }
    }

    [[nodiscard]] const sim::Simulation& simulation() const override {
        return *ahead_.simulation();
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        const remote::AheadStats stats = ahead_.stats();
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

    // Where the host was asked for, as it is remembered, and the key it had
    // when it was met before, if it was.
    std::string where_;
    std::optional<net::Key> expected_;
    // The simulations use the physics engine, and there is no host here to
    // have set it up.
    physics::Runtime runtime_;
    remote::Joining joining_;
    remote::Ahead ahead_;
    bool pace_;
    Pacer pacer_;
    std::vector<host::Told> told_;
};

} // namespace

std::unique_ptr<Reach> reach_to(std::unique_ptr<host::Host> host, const Reaching& how) {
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

std::unique_ptr<Reach> reach_joined(const JoinSetup& setup) {
    const std::optional<net::Address> host = net::address_of(setup.host, setup.port);
    if (!host) {
        std::fprintf(stderr, "ersatsz: there is no machine called %s to be found\n",
                     setup.host.c_str());
        return nullptr;
    }
    std::string why;
    std::unique_ptr<net::Udp> socket = net::open_udp({.ip = 0, .port = 0}, &why);
    if (!socket) {
        std::fprintf(stderr, "ersatsz: no socket can be had: %s\n", why.c_str());
        return nullptr;
    }
    std::printf("ersatsz: finding the host at %s, port %u\n", setup.host.c_str(),
                unsigned{setup.port});
    std::fflush(stdout);
    auto joined = std::make_unique<Joined>(std::move(socket), *host, setup);
    if (!joined->begun()) {
        std::fprintf(stderr, "ersatsz: %s\n", joined->why_not());
        return nullptr;
    }
    return joined;
}

} // namespace client
