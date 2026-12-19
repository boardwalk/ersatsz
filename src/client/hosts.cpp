#include "client/hosts.h"

#include "net/udp.h"
#include "remote/carry.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <optional>
#include <random>
#include <string>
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

std::unique_ptr<host::Host> level_host(const host::Recipe& recipe, bool bot) {
    std::optional<host::Level> made = host::make_level(recipe, {});
    if (!made) {
        return nullptr;
    }
    return std::make_unique<host::Host>(std::move(made->level), std::nullopt, nullptr, bot, recipe);
}

std::unique_ptr<host::Host> world_host(const WorldSetup& setup) {
    // The level's land points into the land of the map, so the host keeps
    // that for as long as it is.
    const host::Recipe recipe = host::world_recipe(
        setup.level, setup.start.value_or(host::kWorldStart), world::kLandBlock, setup.levels);
    std::optional<host::Level> made = host::make_level(recipe, setup.map);
    if (!made) {
        return nullptr;
    }
    std::optional<host::Opened> opened =
        host::open_world(*made->map, {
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
    return std::make_unique<host::Host>(std::move(made->level), std::move(opened->state),
                                        std::move(made->map), setup.bot, recipe);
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

int serve(std::unique_ptr<host::Host> host, const Listening& where) {
    std::unique_ptr<net::Udp> socket = listen_on(where);
    if (!socket) {
        return 1;
    }
    std::printf("ersatsz: a host with no window\n");
    std::fflush(stdout);
    remote::Hosting hosting(*host, std::move(socket), std::random_device()());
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
