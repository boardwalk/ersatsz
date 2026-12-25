#include "decay_checks.h"

#include "common/check.h"
#include "expect.h"
#include "files/files.h"
#include "game/object_messages.h"
#include "sim/input.h"
#include "sim/scripts.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;
constexpr std::uint64_t kSecond = sim::kTicksPerSecond;
constexpr std::uint64_t kMinute = 60 * kSecond;

// Says itself how long it lies there.
constexpr std::string_view kRelic = R"(
return {
    use = function(self, sim, who)
        sim:give(self, who)
    end,
    get_decay_time = function(self)
        return if self.stays then math.huge else 60
    end,
}
)";

sim::Kinds load_kinds_with_relic() {
    const check::Folder folder("ersatsz-decay");
    static_cast<void>(files::write(folder / "relic.luau", kRelic));
    sim::Kinds kinds = game::load_kinds();
    kinds.merge(sim::load_kinds(folder.get_path()));
    return kinds;
}

// A character on level ground that holds one object, and some coins that the
// world put there out of its reach.
class Yard {
public:
    Yard(std::string_view kind, sim::Values values)
        : simulation_(make_floor(), {}, {}, load_kinds_with_relic()) {
        simulation_.add_character(kWho, start_);
        add_object(kind, 0.0F, std::move(values));
        add_object("coins", 8.0F, {{"amount", 3.0}});
        step(4);
        take();
    }

    void step(int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation_.step({});
        }
    }
    // Lets world time pass, as while the world is closed.
    void wait(std::uint64_t ticks) {
        simulation_.set_tick(simulation_.get_tick() + ticks);
        step(2);
    }
    void take() {
        simulation_.step({{kWho, sim::make_input({sim::kUseControl})}});
        step(4);
    }
    void drop() {
        for (const sim::ObjectInfo& held : simulation_.get_held_objects(kWho)) {
            static_cast<void>(
                simulation_.send_request(kWho, "drop", {{"object", sim::ObjectRef{held.id}}}));
        }
        step(4);
    }

    [[nodiscard]] bool is_holding() const {
        return simulation_.get_held_objects(kWho).size() == 1;
    }
    [[nodiscard]] bool is_lying(std::string_view kind) const {
        return std::ranges::any_of(simulation_.get_objects(), [&](const sim::ObjectInfo& each) {
            return each.kind == kind && each.owner == 0;
        });
    }

private:
    void add_object(std::string_view kind, float east, sim::Values values) {
        const game::PartitionMessage message = game::make_object_message(
            std::string(kind), world::normalize(world::add_offset(start_, {east, 0.0F, 0.0F})),
            std::move(values));
        simulation_.send_to_partition(message.at, message.name, message.values);
    }
    static std::vector<world::Piece> make_floor() {
        return {
            world::make_grid_piece(world::Shape::Box,
                                   {.low = kBase + world::Cell(-40, -2, -20), .size = {80, 2, 40}},
                                   world::Surface::Stone, world::Side::East),
        };
    }

    static constexpr world::Cell kBase{100, 40, 100};
    world::Position start_ = world::make_position(kBase);
    sim::Simulation simulation_;
};

void check_usual_time(Expect& expect) {
    Yard yard("key", {{"lock", 1.0}});
    yard.wait(20 * kMinute);
    expect(yard.is_holding(), "an object disappears while someone holds it");
    yard.drop();
    yard.wait(9 * kMinute);
    expect(yard.is_lying("key"), "an object that was put down disappears too soon");
    yard.take();
    yard.wait(5 * kMinute);
    expect(yard.is_holding(), "an object that was picked up again disappears");
    yard.drop();
    yard.wait(9 * kMinute);
    expect(yard.is_lying("key"), "an object put down again does not get its full time");
    yard.wait(kMinute + kSecond);
    expect(!yard.is_lying("key"), "an object does not disappear ten minutes after it was put down");
    expect(yard.is_lying("coins"), "an object that nobody put down disappears");
}

void check_own_time(Expect& expect) {
    Yard brief("relic", {});
    brief.drop();
    brief.wait(50 * kSecond);
    const bool was_there = brief.is_lying("relic");
    brief.wait(11 * kSecond);
    expect(was_there && !brief.is_lying("relic"),
           "an object does not disappear after the time that its kind says");
    Yard lasting("relic", {{"stays", true}});
    lasting.drop();
    lasting.wait(std::uint64_t{24} * 365 * 60 * kMinute);
    expect(lasting.is_lying("relic"), "an object that should stay disappears");
}

} // namespace

bool check_decay() {
    Expect expect;
    check_usual_time(expect);
    check_own_time(expect);
    return expect.is_good();
}

} // namespace simcheck
