#include "quiet_checks.h"

#include "common/check.h"
#include "common/scripts.h"
#include "follower.h"
#include "game/host.h"
#include "game/messages.h"
#include "heard.h"
#include "session/messages.h"
#include "session/server.h"
#include "session/wire.h"
#include "sim/input.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

namespace hostcheck {

using check::expect;

// Ticks say only what differs from the tick before.
void check_quiet_ticks() {
    // A floor of 20 by 10 metres, with the start near its west end.
    world::Level level;
    const world::Cell base(5000, 20, -3000);
    level.pieces.push_back(world::make_grid_piece(
        world::Shape::Box, {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
        world::Surface::Stone, world::Side::East));
    level.start = world::make_position(base + world::Cell(4, 0, 10));
    session::Server host(
        game::create_host(std::move(level), std::nullopt, nullptr, check::get_scripts(), false));
    Follower mine(host);
    static_cast<void>(
        send_request(host, game::Join{.seat = {1}, .character = std::nullopt, .name = {}}));
    bool in_step = true;
    std::size_t quiet_size = 0;
    const auto count_ticks_with_inputs = [&](const sim::Input& input) {
        int with_inputs = 0;
        for (int tick = 0; tick < 30; ++tick) {
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = {1}, .input = input, .tick = {}});
            host.run_tick();
            for (const session::HostMessage& each : sort_messages(host.get_link()).following) {
                if (const auto* update = std::get_if<session::TickUpdate>(&each)) {
                    with_inputs += update->inputs.empty() ? 0 : 1;
                    if (update->inputs.empty() && !update->rules) {
                        quiet_size = session::encode_message(each).size();
                    }
                }
            }
            in_step = mine.is_in_step(host) && in_step;
        }
        return with_inputs;
    };
    const int first = count_ticks_with_inputs(sim::make_push_input(1.0F, 0.0F));
    const int same = count_ticks_with_inputs(sim::make_push_input(1.0F, 0.0F));
    const int other = count_ticks_with_inputs(sim::make_push_input(-1.0F, 0.0F));
    expect(first == 1 && same == 0 && other == 1,
           "a client is told an input once, and again only when it changes");
    expect(quiet_size > 0 && quiet_size < 48, "a tick in which nothing changes is a few bytes");
    expect(in_step && mine.has_character(host.get_simulation().get_characters().front()),
           "a client that is told only the changes still matches the host");
}

} // namespace hostcheck
