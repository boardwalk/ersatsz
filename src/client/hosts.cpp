#include "client/hosts.h"

#include "net/udp.h"
#include "session/carry.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace client {

namespace {

// Whether the program has been told to stop.
std::atomic<bool> stopped = false; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

void stop(int /*signal*/) {
    stopped = true;
}

} // namespace

std::unique_ptr<session::Server> level_host(const game::Recipe& recipe, bool bot) {
    std::optional<game::Level> made = game::make_level(recipe, {});
    if (!made) {
        return nullptr;
    }
    return std::make_unique<session::Server>(
        game::host(std::move(made->level), std::nullopt, nullptr, bot, recipe));
}

std::unique_ptr<session::Server> world_host(const WorldSetup& setup) {
    // The level's land points into the land of the map, so the host keeps
    // that for as long as it is.
    const game::Recipe recipe = game::world_recipe(
        setup.level, setup.start.value_or(game::kWorldStart), world::kLandBlock, setup.levels);
    std::optional<game::Level> made = game::make_level(recipe, setup.map);
    if (!made) {
        return nullptr;
    }
    std::optional<game::Opened> opened =
        game::open_world(*made->map, {
                                         .start = setup.start,
                                         .keep = setup.keep,
                                         .block = world::kLandBlock,
                                         .levels = setup.levels,
                                     });
    if (!opened) {
        return nullptr;
    }
    // The level as the recipe makes it, which is how a client that is told
    // the recipe has it.
    return std::make_unique<session::Server>(game::host(
        std::move(made->level), std::move(opened->state), std::move(made->map), setup.bot, recipe));
}

net::KeyPair kept_keys(const std::optional<std::filesystem::path>& file) {
    if (file) {
        std::string kept;
        if (std::ifstream in(*file); in && std::getline(in, kept)) {
            if (const std::optional<net::Key> secret = net::key_of(kept)) {
                return net::keys_of(*secret);
            }
            std::fprintf(stderr, "ersatsz: %s does not hold a key; a new one is made\n",
                         file->string().c_str());
        }
    }
    const net::KeyPair made = net::keys_of(net::random_key());
    if (file) {
        std::error_code error;
        std::filesystem::create_directories(file->parent_path(), error);
        std::ofstream out(*file, std::ios::trunc);
        out << net::written(made.secret) << '\n';
        out.close();
        // Nobody else on the machine is to read it.
        std::filesystem::permissions(
            *file, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
        if (!out) {
            std::fprintf(stderr, "ersatsz: the keys could not be kept in %s\n",
                         file->string().c_str());
        }
    }
    return made;
}

std::unique_ptr<net::Udp> listen_on(const Listening& where) {
    net::Address on{.ip = 0, .port = where.port};
    if (!where.address.empty()) {
        const std::optional<net::Address> found = net::address_of(where.address, where.port);
        if (!found) {
            std::fprintf(stderr, "ersatsz: there is no address %s to be found\n",
                         where.address.c_str());
            return nullptr;
        }
        on = *found;
    }
    std::string why;
    std::unique_ptr<net::Udp> socket = net::open_udp(on, &why);
    if (!socket) {
        std::fprintf(stderr, "ersatsz: %s%sport %u cannot be had: %s\n", where.address.c_str(),
                     where.address.empty() ? "" : ", ", unsigned{where.port}, why.c_str());
        return nullptr;
    }
    std::printf("ersatsz: clients find the host on %s, port %u\n",
                where.address.empty() ? "every address of this machine" : where.address.c_str(),
                unsigned{socket->port()});
    std::fflush(stdout);
    return socket;
}

int serve(std::unique_ptr<session::Server> host, const Listening& where,
          const std::optional<std::filesystem::path>& keys) {
    std::unique_ptr<net::Udp> socket = listen_on(where);
    if (!socket) {
        return 1;
    }
    std::printf("ersatsz: a host with no window\n");
    std::fflush(stdout);
    const net::KeyPair own = kept_keys(keys);
    std::printf("ersatsz: the host's key is %s\n", net::written(own.shown).c_str());
    std::fflush(stdout);
    session::Hosting hosting(*host, std::move(socket), std::random_device()(), own);
    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    using Clock = std::chrono::steady_clock;
    constexpr std::chrono::nanoseconds kTick(1'000'000'000 / sim::kTicksPerSecond);
    // Behind by more than this, the host does not hurry to make it up.
    constexpr std::chrono::milliseconds kFarBehind(250);
    Clock::time_point next = Clock::now();
    std::size_t clients = 0;
    std::size_t players = 0;
    while (!stopped) {
        hosting.receive();
        host->tick();
        hosting.send();
        if (hosting.clients() != clients || host->players() != players) {
            clients = hosting.clients();
            players = host->players();
            std::printf("ersatsz: %zu clients, %zu players\n", clients, players);
            std::fflush(stdout);
        }
        next += kTick;
        const Clock::time_point now = Clock::now();
        if (next + kFarBehind < now) {
            next = now;
        }
        std::this_thread::sleep_until(next);
    }
    std::printf("ersatsz: the host is told to stop\n");
    return 0;
}

} // namespace client
