#include "client/hosts.h"

#include "logging/logging.h"
#include "net/udp.h"
#include "session/carry.h"
#include "work/work.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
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

const logging::Tag kLog("client.hosts");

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
        setup.level, setup.start.value_or(game::kWorldStart), land::kLandBlock, setup.levels);
    std::optional<game::Level> made = game::make_level(recipe, setup.map);
    if (!made) {
        return nullptr;
    }
    std::optional<game::Opened> opened = game::open_world(*made->map, {
                                                                          .start = setup.start,
                                                                          .keep = setup.keep,
                                                                          .block = land::kLandBlock,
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
            logging::warn(kLog, "{} does not hold a key; a new one is made", file->string());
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
            logging::error(kLog, "the keys could not be kept in {}", file->string());
        }
    }
    return made;
}

std::unique_ptr<net::Udp> listen_on(const Listening& where) {
    net::Address on{.ip = 0, .port = where.port};
    if (!where.address.empty()) {
        const std::optional<net::Address> found = net::address_of(where.address, where.port);
        if (!found) {
            logging::error(kLog, "there is no address {} to be found", where.address);
            return nullptr;
        }
        on = *found;
    }
    std::string why;
    std::unique_ptr<net::Udp> socket = net::open_udp(on, &why);
    if (!socket) {
        logging::error(kLog, "{}{}port {} cannot be had: {}", where.address,
                       where.address.empty() ? "" : ", ", where.port, why);
        return nullptr;
    }
    logging::info(kLog, "clients find the host on {}, port {}",
                  where.address.empty() ? "every address of this machine" : where.address.c_str(),
                  socket->port());
    return socket;
}

int serve(std::unique_ptr<session::Server> host, const Listening& where,
          const std::optional<std::filesystem::path>& keys) {
    std::unique_ptr<net::Udp> socket = listen_on(where);
    if (!socket) {
        return 1;
    }
    logging::info(kLog, "a host with no window");
    const net::KeyPair own = kept_keys(keys);
    logging::info(kLog, "the host's key is {}", net::written(own.shown));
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
    // Each turn is measured as a frame is, for the log to say when one was
    // long (work/work.h): its number is how many there have been.
    const auto milliseconds = [](Clock::duration time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };
    std::uint64_t turn = 0;
    Clock::time_point began = next;
    while (!stopped) {
        hosting.receive();
        const Clock::time_point before = Clock::now();
        host->tick();
        const Clock::time_point after = Clock::now();
        hosting.send();
        if (hosting.clients() != clients || host->players() != players) {
            clients = hosting.clients();
            players = host->players();
            logging::info(kLog, "{} clients, {} players", clients, players);
        }
        next += kTick;
        const Clock::time_point now = Clock::now();
        if (next + kFarBehind < now) {
            next = now;
        }
        std::this_thread::sleep_until(next);
        const Clock::time_point ended = Clock::now();
        turn += 1;
        work::frame_over({
            .number = turn,
            .length = milliseconds(ended - began),
            .waited = milliseconds(ended - now),
            .ticks = milliseconds(after - before),
            .period = milliseconds(kTick),
        });
        began = ended;
    }
    logging::info(kLog, "the host is told to stop");
    return 0;
}

} // namespace client
