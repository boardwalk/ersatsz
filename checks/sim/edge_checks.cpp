#include "edge_checks.h"

#include "common/scripts.h"
#include "expect.h"
#include "record/fields.h"
#include "sim/encoding.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/sim.h"
#include "world/encoding.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};
constexpr sim::CharacterId kOther{2};
constexpr sim::ObjectId kFirst = sim::IdAllocator::kFirstId + 1;
constexpr sim::ObjectId kSecond = kFirst + 1;
constexpr sim::ObjectId kThird = kFirst + 2;

// Level ground of 30 m by 10 m, with `at` in its middle.
std::vector<world::Piece> make_floor(world::Cell at) {
    return {
        world::make_grid_piece(world::Shape::Box,
                               {.low = at - world::Cell(30, 2, 10), .size = {60, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
}

void add_object(sim::Simulation& simulation, sim::ObjectId id, const std::string& kind,
                const world::Position& at) {
    const sim::Object object{
        .id = id,
        .kind = kind,
        .owner = {},
        .position = at,
        .values = {},
        .velocity = {},
        .orientation = {},
    };
    simulation.load_column({
        .column = world::get_column(at),
        .values = {},
        .objects = {object},
    });
}

double get_number(const sim::Simulation& simulation, sim::ObjectId id, std::string_view name) {
    const auto* number = std::get_if<double>(simulation.get_objects().get_value(id, name));
    return number != nullptr ? *number : 0.0;
}

// Each case must fail, but not the two that go before a case to set it up.
constexpr const char* kMistakes = R"(
local function fails(try: () -> ()): number
    return if pcall(try) then 0 else 1
end
return {
    step = function(self, sim)
        if self.caught then
            return
        end
        local bags = {}
        for _, other in sim:find_near(self, 5) do
            if other.kind == "parcel" then
                table.insert(bags, other)
            end
        end
        if #bags < 2 then
            return
        end
        local here = sim:get_position(self)
        local nan = 0 / 0
        local caught = fails(function() self.bad = nan end)
            + fails(function() self.bad = vector.create(nan, 0, 0) end)
            + fails(function() sim:add_offset(here, vector.normalize(vector.zero)) end)
            + fails(function() sim:add_offset(here, vector.create(math.huge, 0, 0)) end)
            + fails(function() sim:find_near(self, nan) end)
            + fails(function() sim:make("nothing like it", here) end)
        self.never = math.huge
        sim:give(bags[1], bags[2])
        caught += fails(function() sim:give(bags[2], bags[1]) end)
        caught += fails(function() sim:give(bags[2], bags[2]) end)
        self.caught = caught
    end,
}
)";

void check_mistakes(Expect& expect) {
    script::Scripts scripts = *check::get_scripts();
    scripts["kinds/mistaken"] = kMistakes;
    const world::Cell middle(100, 40, 100);
    const world::Position at = world::make_position(middle);
    sim::Simulation simulation(
        make_floor(middle), {}, {},
        sim::load_kinds(std::make_shared<const script::Scripts>(std::move(scripts))));
    simulation.add_character(kWho, at);
    add_object(simulation, kFirst, "mistaken", at);
    add_object(simulation, kSecond, "parcel", at);
    add_object(simulation, kThird, "parcel", at);
    for (int tick = 0; tick < 4; ++tick) {
        simulation.step({});
    }
    expect(get_number(simulation, kFirst, "caught") == 8.0,
           "a script can use a number that is not finite, an unknown kind, or a holder that it has "
           "put inside the object");
    const std::vector<sim::ObjectInfo> held = simulation.get_objects().get_held_objects(kThird);
    expect(held.size() == 1 && held.front().id == kSecond,
           "a turn is lost because of a mistake that its script caught");
}

// Destroys a bag, and then gives a coin to it, which the engine's own kinds could do.
class Careless final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        turn.destroy(kSecond);
        turn.give(kThird, kSecond);
    }
};
class Still final : public sim::Kind {
public:
    void step(sim::Turn& /*turn*/) const override {}
};
// Changes itself in every turn, and counts how often it is used.
class Busy final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        turn.set_value("time", turn.get_world_time());
    }
    void use(sim::Turn& turn, sim::ObjectId /*user*/, sim::ObjectId /*with*/) const override {
        const auto* times = std::get_if<double>(turn.get_value(turn.get_self(), "used"));
        turn.set_value("used", (times != nullptr ? *times : 0.0) + 1.0);
    }
};
// Uses whatever is near it, in every turn.
class User final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(8.0F)) {
            if (!sim::is_character(other)) {
                turn.use(other, {});
            }
        }
    }
};

sim::Kinds make_kinds() {
    sim::Kinds kinds = check::load_kinds();
    kinds.by_name.emplace("careless", std::make_unique<Careless>());
    kinds.by_name.emplace("still", std::make_unique<Still>());
    kinds.by_name.emplace("busy", std::make_unique<Busy>());
    kinds.by_name.emplace("user", std::make_unique<User>());
    return kinds;
}

void check_lost_holder(Expect& expect) {
    const world::Cell middle(100, 40, 100);
    const world::Position at = world::make_position(middle);
    sim::Simulation simulation(make_floor(middle), {}, {}, make_kinds());
    simulation.add_character(kWho, at);
    add_object(simulation, kFirst, "careless", at);
    add_object(simulation, kSecond, "still", at);
    add_object(simulation, kThird, "still", at);
    simulation.step({});
    simulation.step({});
    const std::vector<sim::ObjectInfo> all = simulation.get_objects().collect_infos();
    expect(std::ranges::contains(all, kThird, &sim::ObjectInfo::id) &&
               std::ranges::none_of(all, [](const auto& each) { return each.owner == kSecond; }),
           "an object is lost inside one that the same turn destroyed");
}

// The object that is used lies in the column to the west, whose turns come first.
void check_busy_object(Expect& expect) {
    constexpr int kTicks = 10;
    const world::Cell line(world::kSectorCells, 40, 100);
    sim::Simulation simulation(make_floor(line), {}, {}, make_kinds());
    simulation.add_character(kWho, world::make_position(line));
    add_object(simulation, kFirst, "busy", world::make_position(line - world::Cell(4, 0, 0)));
    add_object(simulation, kSecond, "user", world::make_position(line + world::Cell(4, 0, 0)));
    for (int tick = 0; tick < kTicks; ++tick) {
        simulation.step({});
    }
    expect(get_number(simulation, kFirst, "used") == kTicks,
           "an object that changes itself in the same tick cannot always be used");
}

// The world closes between its last column and its first.
void check_closing_line(Expect& expect) {
    const world::Cell line(world::kCellsAround / 2, 40, 100);
    const world::Position west = world::make_position(line - world::Cell(4, 0, 0));
    const world::Position east = world::make_position(line + world::Cell(4, 0, 0));
    expect(west.sector.x == (world::kWorldSectors / 2) - 1 &&
               east.sector.x == -world::kWorldSectors / 2 &&
               world::is_same_or_beside(world::get_column(west), world::get_column(east)),
           "the first and last columns of the world are not beside each other");
    sim::Simulation simulation(make_floor(line), {}, {}, make_kinds());
    simulation.add_character(kWho, west);
    simulation.add_character(kOther, east);
    add_object(simulation, kFirst, "busy", west);
    add_object(simulation, kSecond, "user", east);
    for (int tick = 0; tick < 240; ++tick) {
        simulation.step({{kWho, sim::make_push_input(1.0F, 0.0F)}});
    }
    expect(get_number(simulation, kFirst, "used") > 200.0,
           "an object across the line where the world closes cannot be used");
    const float way = world::get_offset(west, simulation.get_body(kWho).feet).x;
    const float apart = 4.0F - (2.0F * check::kBodyRadius);
    expect(std::abs(way - apart) < 0.1F,
           "a character does not stop at another across the line where the world closes");
    const world::Area before{.low = {(world::kCellsAround / 2) - 4, 0}, .size = {8, 4}};
    const world::Area after{.low = {-world::kCellsAround / 2, 2}, .size = {2, 4}};
    const world::Area beyond{.low = {(-world::kCellsAround / 2) + 4, 2}, .size = {2, 4}};
    expect(is_overlapping(before, after) && is_overlapping(after, before) &&
               !is_overlapping(before, beyond) && !is_overlapping(beyond, before),
           "areas are not compared across the line where the world closes");
}

void check_overlap(Expect& expect) {
    const world::Cell middle(100, 40, 100);
    const world::Position at = world::make_position(middle);
    for (const float apart : {0.0F, 0.3F, 0.6F}) {
        sim::Simulation simulation(make_floor(middle), {}, {}, check::load_kinds());
        const world::Position beside = world::add_offset(at, {apart, 0.0F, 0.0F});
        simulation.add_character(kWho, at);
        simulation.add_character(kOther, beside);
        for (int tick = 0; tick < 60; ++tick) {
            simulation.step({{kWho, sim::make_push_input(-1.0F, 0.0F)}});
        }
        expect(world::get_offset(at, simulation.get_body(kWho).feet).x < -2.0F,
               "a character cannot walk away from one that it overlaps");
        const world::Vec3 moved = world::get_offset(beside, simulation.get_body(kOther).feet);
        expect(std::hypot(moved.x, moved.z) < 2.0F * check::kBodyRadius,
               "a character is pushed further than out of the other");
    }
}

void check_damaged_input(Expect& expect) {
    const world::Cell middle(100, 40, 100);
    sim::Simulation simulation({}, {}, {}, check::load_kinds());
    simulation.add_character(kWho, world::make_position(middle));
    sim::Snapshot saved = simulation.save();
    std::string& body = saved.characters.front().body.bytes;
    // It touches nothing, so its state ends with the count of its contacts.
    std::ranges::fill(body.end() - 4, body.end(), '\xff');
    expect(!simulation.restore(saved), "a body with too many contacts is accepted");
    body.resize(8);
    expect(!simulation.restore(saved), "half of a body is accepted");

    world::Vec3 read;
    for (const float wrong :
         {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 1e20F}) {
        expect(!world::decode(world::encode(world::Vec3(0.0F, wrong, 0.0F)), read),
               "a position that is not usable is accepted");
    }
    sim::Input input = sim::make_sample_input();
    sim::Input again;
    expect(sim::decode(sim::encode(input), again) && again == input,
           "the controls of the game's client are refused");
    sim::push_control(input, std::string(sim::kMaxControlName + 1, 'a'));
    expect(!sim::decode(sim::encode(input), again), "a control with a long name is accepted");
}

} // namespace

bool check_edges() {
    Expect expect;
    check_mistakes(expect);
    check_lost_holder(expect);
    check_busy_object(expect);
    check_closing_line(expect);
    check_overlap(expect);
    check_damaged_input(expect);
    return expect.is_good();
}

} // namespace simcheck
