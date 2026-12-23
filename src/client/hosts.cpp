#include "client/hosts.h"

#include "files/files.h"
#include "logging/logging.h"
#include "net/udp.h"
#include "session/transport.h"
#include "work/work.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace client {

namespace {

const logging::Tag kLog("client.hosts");

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<bool> stop_requested = false;

void request_stop(int /*signal*/) {
    stop_requested = true;
}

} // namespace

std::unique_ptr<session::Server> create_level_host(const game::Recipe& recipe, bool bot) {
    std::optional<game::Level> made = game::make_level(recipe, {});
    if (!made) {
        return nullptr;
    }
    return std::make_unique<session::Server>(
        game::create_host(std::move(made->level), std::nullopt, nullptr, bot, recipe));
}

std::unique_ptr<session::Server> create_world_host(const WorldSetup& setup, bool* already_open) {
    const game::Recipe recipe = game::make_world_recipe(
        setup.flat, setup.start.value_or(game::kWorldStart), land::kLandBlock, setup.levels);
    std::optional<game::Level> made = game::make_level(recipe, setup.map);
    if (!made) {
        logging::log_error(kLog, "could not make a world from the map at {}", setup.map);
        return nullptr;
    }
    std::optional<game::OpenedWorld> opened = game::open_world(*made->map,
                                                               {
                                                                   .start = setup.start,
                                                                   .save_folder = setup.save_folder,
                                                                   .block = land::kLandBlock,
                                                                   .levels = setup.levels,
                                                               },
                                                               already_open);
    if (!opened) {
        return nullptr;
    }
    // Use the level as the recipe makes it, as clients do.
    return std::make_unique<session::Server>(game::create_host(
        std::move(made->level), std::move(opened->state), std::move(made->map), false, recipe));
}

net::KeyPair load_or_create_keys(const std::optional<std::filesystem::path>& file) {
    if (file) {
        std::string kept;
        std::istringstream in(files::read(*file).value_or(""));
        if (std::getline(in, kept)) {
            if (const std::optional<net::Key> secret = net::parse_key(kept)) {
                return net::make_key_pair(*secret);
            }
            logging::log_warning(kLog, "{} does not contain a key; making a new one",
                                 file->string());
        }
    }
    const net::KeyPair made = net::make_key_pair(net::generate_random_key());
    if (file) {
        if (!files::write(*file, net::format_key(made.secret) + '\n', files::Readers::Owner)) {
            logging::log_error(kLog, "could not save the keys to {}", file->string());
        }
    }
    return made;
}

std::unique_ptr<net::Udp> listen_on(const ListenAddress& address) {
    net::Address on{.ip = 0, .port = address.port};
    if (!address.address.empty()) {
        const std::optional<net::Address> found = net::find_address(address.address, address.port);
        if (!found) {
            logging::log_error(kLog, "could not resolve the address {}", address.address);
            return nullptr;
        }
        on = *found;
    }
    std::expected<std::unique_ptr<net::Udp>, std::string> socket = net::open_udp(on);
    if (!socket) {
        logging::log_error(kLog, "could not listen on {}{}port {}: {}", address.address,
                           address.address.empty() ? "" : ", ", address.port, socket.error());
        return nullptr;
    }
    logging::log_info(kLog, "listening on {}, port {}",
                      address.address.empty() ? "every address of this machine"
                                              : address.address.c_str(),
                      (*socket)->get_port());
    return std::move(*socket);
}

int run_server(std::unique_ptr<session::Server> host, const ListenAddress& address,
               const std::optional<std::filesystem::path>& keys) {
    std::unique_ptr<net::Udp> socket = listen_on(address);
    if (!socket) {
        return 1;
    }
    logging::log_info(kLog, "running a server without a window");
    const net::KeyPair key_pair = load_or_create_keys(keys);
    logging::log_info(kLog, "the server's key is {}", net::format_key(key_pair.public_key));
    session::HostTransport hosting(*host, std::move(socket), std::random_device()(), key_pair);
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);
    using Clock = std::chrono::steady_clock;
    constexpr std::chrono::nanoseconds kTick(1'000'000'000 / sim::kTicksPerSecond);
    // When further behind than this, drop the ticks instead of catching up.
    constexpr std::chrono::milliseconds kMaxCatchUp(250);
    Clock::time_point next = Clock::now();
    std::size_t clients = 0;
    std::size_t players = 0;
    // Reported like a frame, so that long ticks are logged (work/work.h).
    const auto milliseconds = [](Clock::duration time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };
    std::uint64_t turn = 0;
    Clock::time_point began = next;
    while (!stop_requested) {
        hosting.receive();
        const Clock::time_point before = Clock::now();
        host->run_tick();
        const Clock::time_point after = Clock::now();
        hosting.send();
        if (hosting.count_clients() != clients || host->count_players() != players) {
            clients = hosting.count_clients();
            players = host->count_players();
            logging::log_info(kLog, "{} clients, {} players", clients, players);
        }
        next += kTick;
        const Clock::time_point now = Clock::now();
        if (next + kMaxCatchUp < now) {
            next = now;
        }
        std::this_thread::sleep_until(next);
        const Clock::time_point ended = Clock::now();
        turn += 1;
        work::finish_frame({
            .number = turn,
            .length = milliseconds(ended - began),
            .waiting = milliseconds(ended - now),
            .ticks = milliseconds(after - before),
            .period = milliseconds(kTick),
        });
        began = ended;
    }
    logging::log_info(kLog, "stopping the server");
    return 0;
}

} // namespace client
