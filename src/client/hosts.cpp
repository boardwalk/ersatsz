#include "client/hosts.h"

#include "files/files.h"
#include "game/host.h"
#include "logging/logging.h"
#include "net/udp.h"
#include "script/scripts.h"
#include "session/transport.h"
#include "timing/timing.h"
#include "work/work.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <optional>
#include <random>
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
    const script::SharedScripts scripts = script::read_scripts();
    std::optional<world::Level> made = game::make_level(recipe, {}, scripts);
    if (!made) {
        return nullptr;
    }
    return std::make_unique<session::Server>(
        game::create_host(std::move(*made), std::nullopt, scripts, bot, recipe));
}

std::unique_ptr<session::Server> create_world_host(const WorldSetup& setup, bool* already_open) {
    const game::Recipe recipe = game::make_world_recipe(
        setup.flat, setup.start.value_or(game::kWorldStart), land::kLandBlock, setup.levels);
    const script::SharedScripts scripts = script::read_scripts();
    std::optional<world::Level> made = game::make_level(recipe, setup.map, scripts);
    if (!made || !made->land) {
        logging::log_error(kLog, "could not make a world from the map at {}", setup.map);
        return nullptr;
    }
    std::optional<game::OpenedWorld> opened = game::open_world(made->land->map,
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
    logging::log_info(kLog, "the world runs at {} ticks a second",
                      opened->state.tick_rate.get_per_second());
    // Use the level as the recipe makes it, as clients do.
    return std::make_unique<session::Server>(
        game::create_host(std::move(*made), std::move(opened->state), scripts, false, recipe));
}

std::optional<net::KeyPair>
load_or_create_keys(const std::optional<std::filesystem::path>& folder) {
    if (!folder) {
        return net::make_key_pair(net::generate_random_key());
    }
    const std::filesystem::path file = *folder / "identity.key";
    std::error_code error;
    if (std::filesystem::exists(file, error) || error) {
        const std::optional<net::Key> secret = net::parse_key(files::read(file).value_or(""));
        if (!secret) {
            logging::log_error(kLog,
                               "could not read a key from {}: repair the file, or delete it "
                               "to get a new key",
                               file.string());
            return std::nullopt;
        }
        return net::make_key_pair(*secret);
    }
    const net::KeyPair made = net::make_key_pair(net::generate_random_key());
    if (!files::write(file, net::format_key(made.secret) + '\n', files::Readers::Owner)) {
        logging::log_error(kLog, "could not save the key to {}", file.string());
        return std::nullopt;
    }
    return made;
}

std::optional<net::KeyPair> load_host_keys(const session::Server& host,
                                           const std::optional<std::filesystem::path>& folder) {
    if (const auto secret = host.get_host_secret()) {
        return net::make_key_pair(*secret);
    }
    return load_or_create_keys(folder);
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
    logging::log_info(kLog, "listening on {}, port {}, with a receive buffer of {} kB",
                      address.address.empty() ? "every address of this machine"
                                              : address.address.c_str(),
                      (*socket)->get_port(), (*socket)->get_receive_buffer_size() / 1024);
    return std::move(*socket);
}

int run_server(std::unique_ptr<session::Server> host, const ListenAddress& address,
               const std::optional<std::filesystem::path>& folder) {
    std::unique_ptr<net::Udp> socket = listen_on(address);
    if (!socket) {
        return 1;
    }
    logging::log_info(kLog, "running a server without a window");
    const std::optional<net::KeyPair> key_pair = load_host_keys(*host, folder);
    if (!key_pair) {
        return 1;
    }
    logging::log_info(kLog, "the server's key is {}", net::format_key(key_pair->public_key));
    session::HostTransport hosting(*host, std::move(socket), std::random_device()(), *key_pair);
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);
    // When further behind than this, drop the ticks instead of catching up.
    constexpr std::chrono::milliseconds kMaxCatchUp(250);
    timing::Time next = timing::get_time();
    std::size_t clients = 0;
    std::size_t players = 0;
    // Reported like a frame, so that long ticks are logged (work/work.h).
    std::uint64_t turn = 0;
    timing::Time began = next;
    while (!stop_requested) {
        hosting.receive();
        const timing::Stopwatch stopwatch;
        host->run_tick();
        // A tick can change the rate.
        const timing::Duration tick = host->get_simulation().get_tick_rate().get_length();
        const timing::Duration ticked = stopwatch.get_elapsed();
        hosting.send();
        if (hosting.count_clients() != clients || host->count_players() != players) {
            clients = hosting.count_clients();
            players = host->count_players();
            logging::log_info(kLog, "{} clients, {} players", clients, players);
        }
        next += tick;
        const timing::Time now = timing::get_time();
        if (next + kMaxCatchUp < now) {
            next = now;
        }
        std::this_thread::sleep_until(next);
        const timing::Time ended = timing::get_time();
        turn += 1;
        work::finish_frame({
            .number = turn,
            .length = timing::convert_to_milliseconds(ended - began),
            .waiting = timing::convert_to_milliseconds(ended - now),
            .ticks = timing::convert_to_milliseconds(ticked),
            .period = timing::convert_to_milliseconds(tick),
        });
        began = ended;
    }
    logging::log_info(kLog, "stopping the server");
    return 0;
}

} // namespace client
