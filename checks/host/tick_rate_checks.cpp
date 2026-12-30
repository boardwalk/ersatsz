#include "tick_rate_checks.h"
#include "admin.h"

#include "common/check.h"
#include "common/scripts.h"
#include "far.h"
#include "game/host.h"
#include "heard.h"
#include "session/lag.h"
#include "session/server.h"
#include "timing/tick_rate.h"

#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>

namespace hostcheck {

using check::expect;

// The rate changes while a distant client's character runs.
void check_tick_rate_changed(const std::shared_ptr<const land::MapLand>& map,
                             const std::filesystem::path& folder) {
    std::optional<game::WorldState> opened = game::open_world(folder);
    if (!opened) {
        expect(false, "a world is made to change its tick rate");
        return;
    }
    {
        auto game = std::make_unique<game::Host>(make_land_level(map), std::move(*opened),
                                                 check::get_scripts(), false, game::Recipe(),
                                                 script::read_scripts);
        game::Host& changing = *game;
        session::Server host(std::move(game));
        hostcheck::create_account(host, "ann");
        Far far(host, {.delay = 3, .jitter = 1, .loss = 0.05F, .seed = 3});
        std::deque<session::ClientMessage>& asks = far.lag.get_link()->to_host;
        asks.emplace_back(game::Login{.seat = {1}, .name = "ann", .proof = {1, 2, 3}});
        asks.emplace_back(game::Join{.seat = {1}, .character = {}, .name = "Ann"});
        int tick = 0;
        const auto run = [&](std::uint32_t ticks) {
            for (std::uint32_t count = 0; count < ticks; ++count) {
                far.run_both(host, {{{1}, walk_square(tick, 25)}});
                tick += 1;
            }
        };
        run(240);
        for (const std::uint32_t rate : {20U, 90U}) {
            constexpr std::uint32_t kSeconds = 4;
            const double before = host.get_simulation().get_world_time();
            changing.set_tick_rate(timing::TickRate(rate));
            const double after = host.get_simulation().get_world_time();
            run(rate * kSeconds);
            expect(before == after &&
                       std::abs(host.get_simulation().get_world_time() - before - kSeconds) < 1e-6,
                   "world time goes on evenly when the tick rate changes");
            const session::PredictionStats stats = far.ahead.get_stats();
            const sim::Simulation* const followed = far.ahead.get_confirmed_simulation();
            expect(followed != nullptr && stats.mismatches == 0 &&
                       followed->get_tick_rate() == timing::TickRate(rate) &&
                       followed->get_tick() + rate > host.get_simulation().get_tick(),
                   "a client changes to the host's new tick rate at the same tick");
        }
    }
    const std::optional<game::WorldState> again = game::open_world(folder);
    expect(again && again->tick_rate == timing::TickRate(90), "a world keeps its tick rate");
}

} // namespace hostcheck
