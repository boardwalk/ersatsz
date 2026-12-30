#include "physics_checks.h"

#include "common/scripts.h"
#include "expect.h"
#include "sim/sim.h"
#include "world/pieces.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};
// Close to a line between two columns, which is at 4096.
constexpr world::Cell kMiddle(4092, 40, 3000);

std::vector<world::Piece> make_ground() {
    const auto make = [](world::Cell low, world::Cell size, world::Shape shape) {
        return world::make_grid_piece(shape, {.low = kMiddle + low, .size = size},
                                      world::Surface::Stone, world::Side::West);
    };
    return {
        make({-60, -2, -60}, {120, 2, 120}, world::Shape::Box),
        // Down to the east, to 6 m before the middle.
        make({-32, 0, 20}, {20, 8, 6}, world::Shape::Ramp),
    };
}

struct Block {
    world::Vec3 offset;
    sim::Values values;
    world::Vec3 velocity;
};

class Setup {
public:
    explicit Setup(const std::vector<Block>& blocks) : simulation_(make_empty()) {
        simulation_.add_character(kWho, get_position({0.0F, 0.0F, -8.0F}));
        std::uint64_t number = 1;
        for (const Block& block : blocks) {
            const world::Position position = get_position(block.offset);
            simulation_.load_column({
                .column = {position.sector.x, 0, position.sector.z},
                .values = {},
                .objects =
                    {
                        {
                            .id = get_id(number),
                            .kind = "block",
                            .owner = {},
                            .position = position,
                            .values = block.values,
                            .velocity = block.velocity,
                            .orientation = {},
                            .angular_velocity = {},
                        },
                    },
            });
            number += 1;
        }
    }

    static sim::Simulation make_empty() {
        return sim::Simulation(make_ground(), {}, {}, check::load_kinds());
    }
    static world::Position get_position(world::Vec3 offset) {
        return world::normalize(world::add_offset(world::make_position(kMiddle), offset));
    }
    static sim::ObjectId get_id(std::uint64_t number) {
        return sim::IdAllocator::kFirstId + number;
    }

    [[nodiscard]] world::Vec3 get_offset(std::uint64_t number) const {
        return world::get_offset(world::make_position(kMiddle),
                                 simulation_.get_objects().get_info(get_id(number)).position);
    }
    [[nodiscard]] sim::Simulation& get_simulation() {
        return simulation_;
    }

    void step(int ticks, const sim::Inputs& inputs = {}) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation_.step(inputs);
        }
    }

    // Steps on, and counts the starts from which a restored simulation does something else.
    int count_differing(int starts, const sim::Inputs& inputs = {}) {
        constexpr int kAhead = 12;
        int differing = 0;
        for (int start = 0; start < starts; ++start) {
            const sim::Snapshot now = simulation_.save();
            sim::Simulation other = make_empty();
            other.set_clock(simulation_.get_clock());
            sim::Simulation same = make_empty();
            same.set_clock(simulation_.get_clock());
            bool matches =
                other.restore(now) && same.restore(now) && other.hash() == simulation_.hash();
            // Goes on, back, and on again.
            for (int tick = 0; tick < kAhead; ++tick) {
                same.step(inputs);
            }
            matches = same.restore(now) && matches;
            for (int tick = 0; tick < kAhead; ++tick) {
                simulation_.step(inputs);
                other.step(inputs);
                same.step(inputs);
                matches = matches && simulation_.hash() == other.hash() &&
                          simulation_.hash() == same.hash();
            }
            differing += matches ? 0 : 1;
        }
        return differing;
    }

private:
    sim::Simulation simulation_;
};

// Boxes that fall on each other, over the line between the columns.
void check_pile(Expect& expect) {
    std::vector<Block> blocks;
    for (int each = 0; each < 8; ++each) {
        const auto number = static_cast<float>(each);
        blocks.push_back({
            .offset =
                {
                    1.5F + (std::fmod(number, 3.0F) * 0.4F),
                    1.0F + (number * 1.2F),
                    std::fmod(number, 2.0F) * 0.3F,
                },
            .values = {{"mass", 20.0 + (10.0 * each)}},
            .velocity = {},
        });
    }
    Setup pile(blocks);
    expect(pile.count_differing(40) == 0, "a pile that was restored settles differently");
    pile.step(600);
    std::vector<world::Vec3> before;
    float lowest = 10.0F;
    for (std::uint64_t each = 1; each <= blocks.size(); ++each) {
        before.push_back(pile.get_offset(each));
        lowest = std::min(lowest, before.back().y);
    }
    pile.step(120);
    bool rests = true;
    for (std::uint64_t each = 1; each <= blocks.size(); ++each) {
        rests = rests && pile.get_offset(each) == before.at(each - 1);
    }
    expect(rests && lowest > -0.1F, "a pile does not come to rest on the ground");
    expect(pile.count_differing(3) == 0, "a pile that sleeps wakes when it is restored");
}

// A heavy ball that rolls down a ramp and over the line, into a box.
void check_ball(Expect& expect) {
    Setup ramp({
        {
            .offset = {-14.0F, 4.5F, 11.5F},
            .values = {{"mass", 50.0}, {"radius", 0.5}},
            .velocity = {},
        },
        {
            .offset = {6.0F, 0.5F, 11.5F},
            .values = {{"mass", 10.0}},
            .velocity = {},
        },
    });
    expect(ramp.count_differing(30) == 0, "a ball that was restored rolls differently");
    const auto& objects = ramp.get_simulation().get_objects();
    const auto* pushed = std::get_if<double>(objects.get_value(Setup::get_id(2), "pushed"));
    expect(ramp.get_offset(1).x > 5.0F && ramp.get_offset(2).x > 7.0F && pushed != nullptr &&
               *pushed > 20.0,
           "a ball does not roll down a ramp and knock a box away");
    expect(std::abs(ramp.get_offset(1).y - 0.5F) < 0.02F, "a ball does not roll on the ground");
}

// A character that runs into a box beyond the line.
void check_character(Expect& expect) {
    Setup run({
        {
            .offset = {4.0F, 0.5F, -8.0F},
            .values = {{"mass", 20.0}},
            .velocity = {},
        },
    });
    const sim::Inputs pushes = {{kWho, sim::make_push_input(1.0F, 0.0F)}};
    expect(run.count_differing(10, pushes) == 0,
           "a character that was restored pushes a box differently");
    const float way =
        world::get_offset(Setup::get_position({}), run.get_simulation().get_body(kWho).feet).x;
    expect(way > 5.0F && run.get_offset(1).x > 6.0F, "a character does not push a light box");
}

// A box that sleeps on another one, which then goes away.
void check_waking(Expect& expect) {
    Setup stack({
        {
            .offset = {-3.0F, 0.5F, 0.0F},
            .values = {{"decays_at", 5.0}, {"mass", 50.0}},
            .velocity = {},
        },
        {
            .offset = {-3.0F, 1.5F, 0.0F},
            .values = {{"mass", 50.0}},
            .velocity = {},
        },
    });
    stack.step(280);
    const float before = stack.get_offset(2).y;
    stack.step(100);
    expect(std::abs(before - 1.5F) < 0.05F && std::abs(stack.get_offset(2).y - 0.5F) < 0.05F,
           "a body that sleeps on another stays in the air when that is gone");
}

// The ground under a box that sleeps goes away.
void check_lost_ground(Expect& expect) {
    sim::PlacedPieces placed;
    const world::Box block{.low = kMiddle + world::Cell(-20, 0, -4), .size = {8, 4, 8}};
    placed.groups.push_back({
        .id = 1,
        .pieces = {world::make_grid_piece(world::Shape::Box, block)},
    });
    const auto find_placed = [&placed](world::Cell, world::Cell) { return placed; };
    sim::Simulation simulation(make_ground(), {}, find_placed, check::load_kinds());
    simulation.add_character(kWho, Setup::get_position({0.0F, 0.0F, -8.0F}));
    const world::Position on_top = Setup::get_position({-8.0F, 2.5F, 0.0F});
    simulation.load_column({
        .column = {on_top.sector.x, 0, on_top.sector.z},
        .values = {},
        .objects =
            {
                {
                    .id = Setup::get_id(1),
                    .kind = "block",
                    .owner = {},
                    .position = on_top,
                    .values = {},
                    .velocity = {},
                    .orientation = {},
                    .angular_velocity = {},
                },
            },
    });
    const auto measure = [&] {
        for (int tick = 0; tick < 120; ++tick) {
            simulation.step({});
        }
        return world::get_offset(world::make_position(kMiddle),
                                 simulation.get_objects().get_info(Setup::get_id(1)).position)
            .y;
    };
    const float before = measure();
    placed.groups.clear();
    simulation.reload_ground({{.low = {kMiddle.x - 20, kMiddle.z - 4}, .size = {8, 8}}});
    const float after = measure();
    expect(std::abs(before - 2.5F) < 0.05F && std::abs(after - 0.5F) < 0.05F,
           "a body that sleeps stays in the air when the ground under it is gone");
}

// One that falls, and is then put somewhere else.
void check_put_back(Expect& expect) {
    sim::Simulation simulation = Setup::make_empty();
    simulation.add_character(kWho, Setup::get_position({0.0F, 60.0F, -8.0F}));
    for (int tick = 0; tick < 40; ++tick) {
        simulation.step({});
    }
    sim::CharacterObjects moved = simulation.remove_character(kWho);
    const float speed = moved.character.velocity.y;
    moved.character.position = Setup::get_position({0.0F, 30.0F, -8.0F});
    simulation.add_character(std::move(moved));
    expect(speed < -5.0F && simulation.get_body(kWho).velocity == world::Vec3(),
           "a character that comes back still falls");
}

// Pushes something in every turn that is not there.
class Pusher final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        turn.set_value("done", true);
        turn.push(Setup::get_id(9), {0.0F, 1.0F, 0.0F}, std::nullopt);
    }
};

void check_lost_push(Expect& expect) {
    sim::Kinds kinds = check::load_kinds();
    kinds.by_name["block"] = std::make_unique<Pusher>();
    sim::Simulation simulation(make_ground(), {}, {}, std::move(kinds));
    simulation.add_character(kWho, Setup::get_position({}));
    const world::Position position = Setup::get_position({-3.0F, 0.0F, 0.0F});
    simulation.load_column({
        .column = {position.sector.x, 0, position.sector.z},
        .values = {},
        .objects =
            {
                {
                    .id = Setup::get_id(1),
                    .kind = "block",
                    .owner = {},
                    .position = position,
                    .values = {},
                    .velocity = {},
                    .orientation = {},
                    .angular_velocity = {},
                },
            },
    });
    simulation.step({});
    simulation.step({});
    expect(simulation.get_objects().get_value(Setup::get_id(1), "done") != nullptr,
           "a turn is lost because it pushed something that is gone");
}

} // namespace

bool check_physics() {
    Expect expect;
    check_pile(expect);
    check_ball(expect);
    check_character(expect);
    check_waking(expect);
    check_lost_ground(expect);
    check_put_back(expect);
    check_lost_push(expect);
    return expect.is_good();
}

} // namespace simcheck
