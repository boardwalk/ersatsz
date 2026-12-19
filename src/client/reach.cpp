#include "client/reach.h"

#include "account/account.h"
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

// What was kept of the passwords of the accounts the player has logged in
// to, in their folder: a line for each, where the host was found, the
// account's name and the proof that goes with its password there. Whoever
// can read it can be the player on that host, so it is the player's alone
// to read.
std::filesystem::path logins_file(const std::filesystem::path& own) {
    return own / "logins.txt";
}

std::optional<account::Proof> logged_in_before(const std::optional<std::filesystem::path>& own,
                                               const std::string& where, const std::string& name) {
    if (!own) {
        return std::nullopt;
    }
    std::ifstream in(logins_file(*own));
    std::string at;
    std::string who;
    std::string proof;
    std::optional<account::Proof> found;
    // The last line for it is the newest.
    while (in >> at >> who >> proof) {
        if (at == where && who == name) {
            found = net::key_of(proof);
        }
    }
    return found;
}

void remember_login(const std::optional<std::filesystem::path>& own, const std::string& where,
                    const std::string& name, const account::Proof& proof) {
    if (!own) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(*own, error);
    const std::filesystem::path file = logins_file(*own);
    std::ofstream out(file, std::ios::app);
    out << where << ' ' << name << ' ' << net::written(proof) << '\n';
    out.close();
    std::filesystem::permissions(
        file, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
}

// What was kept for an account on a host is kept no longer: a line after
// the others that says so.
void forget_login(const std::optional<std::filesystem::path>& own, const std::string& where,
                  const std::string& name) {
    if (!own) {
        return;
    }
    std::ofstream out(logins_file(*own), std::ios::app);
    out << where << ' ' << name << " -\n";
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
        : host_(std::move(host)), lag_(host_->connect(true),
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
          ahead_(joining_.link()), pace_(setup.pace) {}

    // One tick of finding the host and having it know the player: until
    // the host has said how things stand, and has answered who the player
    // is if it asks; or will not; or has not answered for the ten seconds
    // it is given, and a little over. False once that is over, either way.
    [[nodiscard]] bool find(const JoinSetup& setup) {
        constexpr int kLongest = 660;
        if (phase_ != Phase::Finding && phase_ != Phase::Knowing) {
            return false;
        }
        tick({});
        waited_ += 1;
        if (phase_ == Phase::Finding && begun()) {
            // A host met for the first time is the one this place means
            // from now on.
            if (!expected_ && joining_.host_key()) {
                remember(setup.own, where_, *joining_.host_key());
            }
            log_in(setup);
        } else if (phase_ == Phase::Finding && (over() || waited_ > kLongest)) {
            failed(why_not());
        } else if (phase_ == Phase::Knowing && logged_in_) {
            if (!remembered_) {
                remember_login(setup.own, where_, name_, proof_);
            }
            phase_ = Phase::Found;
        } else if (phase_ == Phase::Knowing && denied_) {
            // One kept from before that is not right any more is not kept.
            if (remembered_) {
                forget_login(setup.own, where_, name_);
            }
            failed(remembered_ ? "the saved password is no longer right: type the new one"
                               : "that is not the account's password");
        } else if (phase_ == Phase::Knowing && (over() || waited_ > kLongest)) {
            failed("the host did not say whether it knows the player");
        }
        return phase_ == Phase::Finding || phase_ == Phase::Knowing;
    }
    [[nodiscard]] bool found() const {
        return phase_ == Phase::Found;
    }
    // What it is about, a few words; and why it came to nothing, if it did.
    [[nodiscard]] const char* doing() const {
        return phase_ == Phase::Knowing ? "Saying who you are" : "Finding the host";
    }
    [[nodiscard]] const std::string& why() const {
        return why_;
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

    // Whether there is a simulation to draw from.
    [[nodiscard]] bool begun() const {
        return ahead_.simulation() != nullptr;
    }
    [[nodiscard]] bool may_fly() const override {
        return !accounts_.kept ||
               (logged_in_ &&
                std::ranges::find(logged_in_->flags, account::kAdmin) != logged_in_->flags.end());
    }
    [[nodiscard]] std::optional<std::uint64_t> usual_character() const override {
        return logged_in_ && !logged_in_->characters.empty()
                   ? std::optional(logged_in_->characters.front())
                   : std::nullopt;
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
        for (host::Told& told : ahead_.hear()) {
            // What is said of who the player is, is for here.
            if (const auto* accounts = std::get_if<host::Accounts>(&told)) {
                accounts_ = *accounts;
            } else if (const auto* in = std::get_if<host::LoggedIn>(&told)) {
                logged_in_ = *in;
            } else if (std::holds_alternative<host::Denied>(told)) {
                denied_ = true;
            } else {
                told_.push_back(std::move(told));
            }
        }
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

    void failed(std::string why) {
        why_ = std::move(why);
        phase_ = Phase::Failed;
    }

    // Says who the player is, to a host that asks: with what was kept of
    // their password the last time, or with the password, which is then
    // asked for. A host that does not ask is found already.
    void log_in(const JoinSetup& setup) {
        if (!accounts_.kept) {
            phase_ = Phase::Found;
            return;
        }
        const std::optional<std::string> name =
            setup.login ? account::name_of(*setup.login) : std::nullopt;
        if (!name) {
            failed(setup.login && !setup.login->empty()
                       ? "that is not a name an account can have: three to twenty-four "
                         "letters, digits, hyphens and underlines"
                       : "the host keeps accounts: it has to be told a name");
            return;
        }
        // A password that is given is the one to go by, and is kept if it
        // is right; with none, what was kept the last time.
        const std::optional<std::string> password =
            setup.password ? setup.password() : std::nullopt;
        std::optional<account::Proof> proof;
        if (password) {
            proof = account::proof_of(accounts_.realm, *name, *password);
        } else {
            proof = logged_in_before(setup.own, where_, *name);
            remembered_ = proof.has_value();
        }
        if (!proof) {
            failed("the host keeps accounts: it has to be told a password");
            return;
        }
        name_ = *name;
        proof_ = *proof;
        joining_.link()->asked.emplace_back(host::Login{.name = name_, .proof = proof_});
        phase_ = Phase::Knowing;
        waited_ = 0;
    }

    // How far finding the host has got; how many ticks the host has been
    // waited for; and why it came to nothing, if it did.
    enum class Phase : std::uint8_t { Finding, Knowing, Found, Failed };
    Phase phase_ = Phase::Finding;
    int waited_ = 0;
    std::string why_;
    // Who the player says they are, with what, and whether that was kept
    // from the last time.
    std::string name_;
    account::Proof proof_{};
    bool remembered_ = false;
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
    // Whether the host keeps accounts, and what it has said of who the
    // player is.
    host::Accounts accounts_;
    std::optional<host::LoggedIn> logged_in_;
    bool denied_ = false;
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
        return joined_ ? joined_->doing() : "";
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

bool login_kept(const JoinSetup& setup) {
    const std::optional<std::string> name =
        setup.login ? account::name_of(*setup.login) : std::nullopt;
    return name && logged_in_before(setup.own, setup.host + ":" + std::to_string(setup.port), *name)
                       .has_value();
}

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
