#include "join_checks.h"

#include "admin.h"
#include "common/check.h"
#include "common/scripts.h"
#include "game/commands.h"
#include "game/host.h"
#include "game/messages.h"
#include "heard.h"
#include "record/fields.h"
#include "record/struct_cbor.h"
#include "record/variant.h"
#include "session/link.h"
#include "session/server.h"
#include "store/store.h"

#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

namespace {

using check::expect;

std::optional<game::OpenedWorld> open(const std::shared_ptr<const land::MapLand>& map,
                                      const std::filesystem::path& folder) {
    return game::open_world(map, {.start = {}, .save_folder = folder, .block = 4, .levels = 11});
}

void check_old_worlds(const std::shared_ptr<const land::MapLand>& map,
                      const std::filesystem::path& folder) {
    for (int time = 0; time < 2; ++time) {
        std::optional<game::OpenedWorld> opened = open(map, folder);
        if (!opened) {
            expect(false, "a world is made to be moved aside");
            return;
        }
        store::Batch batch;
        batch.put("world/format", record::encode_cbor(std::uint64_t{1}));
        opened->state.store->write(std::move(batch));
    }
    expect(open(map, folder).has_value() && std::filesystem::exists(folder / "world-format-1") &&
               std::filesystem::exists(folder / "world-format-1-2"),
           "a second old world is moved aside without deleting the first");
}

// The answers to a client's logins since the last look.
std::vector<std::string> read_logins(session::Link& link) {
    std::vector<std::string> told;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const session::HostMessage& each = link.to_client.front();
        if (const auto* denied = std::get_if<game::LoginDenied>(&each)) {
            told.push_back(denied->reason);
        } else if (const auto* accepted = std::get_if<game::LoginAccepted>(&each)) {
            told.push_back(accepted->flags.empty() ? "in" : "in as " + accepted->flags.front());
        }
    }
    return told;
}

void check_logins(session::Server& host) {
    create_account(host, "bob");
    const std::shared_ptr<session::Link> bob = host.connect();
    const auto log_in = [&](session::Link& link, const char* name, const account::Proof& proof) {
        link.to_host.emplace_back(game::Login{.seat = {1}, .name = name, .proof = proof});
        host.receive_messages();
        return read_logins(link);
    };
    expect(log_in(*bob, "bob", {1, 2, 3}) == std::vector<std::string>{"in"}, "a client logs in");
    host.get_link()->to_host.emplace_back(game::Command{
        .seat = {1},
        .number = 1,
        .value = record::make_variant_value(
            game::AdminCommand(game::SetFlag{.account = "bob", .flag = "admin"})),
    });
    host.receive_messages();
    expect(read_logins(*bob) == std::vector<std::string>{"in as admin"},
           "a client that is logged in is told when the flags of its account change");
    const std::shared_ptr<session::Link> stranger = host.connect();
    for (const char* name : {"one", "two", "three", "four", "five"}) {
        static_cast<void>(log_in(*stranger, name, {4}));
    }
    expect(log_in(*stranger, "bob", {1, 2, 3}) ==
               std::vector<std::string>{std::string(game::LoginDenied::kTooMany)},
           "after too many wrong passwords, a client is not told that the right one is wrong");
}

// More than fit beside the first one.
void check_crowd(session::Server& host) {
    constexpr int kClients = 3;
    constexpr int kSeats = 6;
    std::vector<std::shared_ptr<session::Link>> links;
    for (int client = 0; client < kClients; ++client) {
        const std::string account = std::format("crowd{}", client);
        create_account(host, account.c_str());
        const std::shared_ptr<session::Link>& link = links.emplace_back(host.connect());
        for (int number = 1; number <= kSeats; ++number) {
            const session::Seat seat{static_cast<std::uint32_t>(number)};
            const std::string name = {
                'C',
                static_cast<char>('a' + client),
                static_cast<char>('a' + number),
            };
            link->to_host.emplace_back(
                game::Login{.seat = seat, .name = account, .proof = {1, 2, 3}});
            link->to_host.emplace_back(game::Join{.seat = seat, .character = {}, .name = name});
        }
    }
    // A host only takes a few requests from each client in a tick.
    for (int tick = 0; tick < 2 * kSeats; ++tick) {
        host.run_tick();
    }
    const sim::Simulation& simulation = host.get_simulation();
    const std::vector<sim::CharacterId> all = simulation.get_characters();
    bool is_apart = true;
    for (const sim::CharacterId one : all) {
        for (const sim::CharacterId other : all) {
            const world::Vec3 way = world::get_offset(simulation.get_character_feet(one),
                                                      simulation.get_character_feet(other));
            is_apart = is_apart && (one == other || std::hypot(way.x, way.z) > 0.9F);
        }
    }
    expect(all.size() == 1 + (kClients * kSeats) && is_apart,
           "many new characters each get a free spot near the first one");
}

} // namespace

void check_joining(const std::shared_ptr<const land::MapLand>& map,
                   const std::filesystem::path& folder) {
    check_old_worlds(map, folder / "old");
    std::optional<game::OpenedWorld> opened = open(map, folder / "crowd");
    if (!opened) {
        expect(false, "a world is made to join");
        return;
    }
    make_admin(*opened->state.store, "ann");
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                           check::get_scripts(), false));
    host.get_link()->to_host.emplace_back(
        game::Login{.seat = {1}, .name = "ann", .proof = {1, 2, 3}});
    host.get_link()->to_host.emplace_back(game::Join{.seat = {1}, .character = {}, .name = "Ann"});
    for (int tick = 0; tick < 30; ++tick) {
        host.run_tick();
    }
    check_logins(host);
    check_crowd(host);
}

} // namespace hostcheck
