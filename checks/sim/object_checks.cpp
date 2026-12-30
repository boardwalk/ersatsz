#include "object_checks.h"
#include "common/scripts.h"

#include "collision_checks.h"
#include "expect.h"
#include "game/object_messages.h"
#include "sim/encoding.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/sim.h"
#include "turn_checks.h"
#include "turned_checks.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};
constexpr sim::CharacterId kOther{2};

// Level ground, with the line between two columns 4 m east of the middle.
constexpr world::Cell kBase(4096 - 12, 40, -1900);

world::Position get_middle() {
    return world::make_position(kBase + world::Cell(4, 0, 10));
}

std::vector<world::Piece> make_floor() {
    return {
        world::make_grid_piece(world::Shape::Box,
                               {.low = kBase + world::Cell(0, -2, 0), .size = {40, 2, 20}},
                               world::Surface::Stone, world::Side::East),
    };
}

sim::Simulation make_simulation() {
    return sim::Simulation(make_floor(), {}, {}, check::load_kinds());
}

void add_ball(sim::Simulation& simulation) {
    const game::PartitionMessage message = game::make_object_message("ball", get_middle(), {});
    simulation.send_to_partition(message.at, message.name, message.values);
}

void run_ticks(sim::Simulation& simulation, int ticks) {
    for (int tick = 0; tick < ticks; ++tick) {
        simulation.step({});
    }
}

// Presses `use` for everyone for a tick, and lets it go.
void use_nearest_objects(sim::Simulation& simulation) {
    sim::Inputs inputs;
    for (const sim::CharacterId who : simulation.get_characters()) {
        inputs[who] = sim::make_input({sim::kUseControl});
    }
    simulation.step(inputs);
    run_ticks(simulation, 2);
}

void drop(sim::Simulation& simulation, sim::CharacterId who, sim::ObjectId object) {
    static_cast<void>(simulation.send_request(who, "drop", {{"object", object}}));
    run_ticks(simulation, 2);
}

// Without the characters.
std::vector<sim::ObjectInfo> get_balls(const sim::Simulation& simulation) {
    std::vector<sim::ObjectInfo> balls = simulation.get_objects().collect_infos();
    std::erase_if(balls, [](const sim::ObjectInfo& each) { return sim::is_character(each.id); });
    return balls;
}

// True if there is one ball, and this one holds it. Zero is for one on the ground.
bool is_only_with(const sim::Simulation& simulation, sim::ObjectId holder) {
    const std::vector<sim::ObjectInfo> balls = get_balls(simulation);
    return balls.size() == 1 && balls.front().owner == holder;
}

void check_ownership(Expect& expect) {
    sim::Simulation simulation = make_simulation();
    add_ball(simulation);
    simulation.add_character(kWho, get_middle());
    simulation.add_character(kOther, get_middle());
    run_ticks(simulation, 4);
    expect(is_only_with(simulation, {}), "a character took an object without using it");
    use_nearest_objects(simulation);
    expect(is_only_with(simulation, kWho),
           "two characters used one object in the same tick, and the first is not the only one "
           "with it");
    // The ball leaves with the character.
    sim::CharacterObjects left = simulation.remove_character(kWho);
    std::vector<sim::Object>& held = left.held_objects;
    run_ticks(simulation, 4);
    sim::Simulation again = make_simulation();
    expect(left.character.id == kWho && left.character.kind == sim::kCharacterKind &&
               held.size() == 1 && held.front().kind == "ball" && held.front().owner == kWho &&
               get_balls(simulation).empty() && again.restore(simulation.save()) &&
               again.hash() == simulation.hash(),
           "the objects a character holds did not leave the simulation with it");
    // Another's object and a duplicate must both be ignored.
    sim::Object others = held.front();
    others.id = others.id + 1;
    others.owner = kOther;
    held.push_back(others);
    held.push_back(held.front());
    simulation.add_character(left);
    run_ticks(simulation, 2);
    expect(is_only_with(simulation, kWho),
           "a character that came back does not hold exactly what it held");
    drop(simulation, kOther, held.front().id);
    expect(is_only_with(simulation, kWho), "a character put down what another one holds");
    drop(simulation, kWho, held.front().id);
    expect(is_only_with(simulation, {}), "an object put on the ground does not exist");
    static_cast<void>(simulation.remove_character(kWho));
    use_nearest_objects(simulation);
    expect(is_only_with(simulation, kOther), "an object put down cannot be picked up again");
    static_cast<void>(simulation.remove_character(kOther));
    expect(get_balls(simulation).empty() && !simulation.has_body(kOther),
           "an object held by a character is still there after the character left");
}

// From high above the ground, and where there is none.
void check_putting_down(Expect& expect) {
    sim::Simulation simulation = make_simulation();
    add_ball(simulation);
    simulation.add_character(kWho, get_middle());
    run_ticks(simulation, 2);
    use_nearest_objects(simulation);
    const auto drop_from = [&](world::Vec3 offset) {
        sim::CharacterObjects moved = simulation.remove_character(kWho);
        const sim::ObjectId ball = moved.held_objects.front().id;
        moved.character.position = world::normalize(world::add_offset(get_middle(), offset));
        simulation.add_character(std::move(moved));
        drop(simulation, kWho, ball);
    };
    drop_from({-60.0F, 0.0F, 0.0F});
    expect(is_only_with(simulation, kWho), "an object was put down where there is no ground");
    drop_from({6.0F, 5.0F, 0.0F});
    const world::Vec3 off = world::get_offset(get_middle(), get_balls(simulation).front().position);
    expect(is_only_with(simulation, {}) && std::abs(off.y) < 0.05F && std::abs(off.x - 6.0F) < 0.2F,
           "an object put down in the air, in the next column, is not on the ground below");
}

// Objects leave the simulation when no character is near, and must come back
// the same.
void check_resting_columns(Expect& expect) {
    const world::Position far =
        world::add_offset(get_middle(), {4.0F * world::kSectorSize, 0.0F, 0.0F});
    sim::Simulation simulation = make_simulation();
    add_ball(simulation);
    simulation.add_character(kWho, get_middle());
    const auto put_at = [&](sim::Simulation& which, const world::Position& where) {
        static_cast<void>(which.remove_character(kWho));
        which.add_character(kWho, where);
        run_ticks(which, 2);
    };
    run_ticks(simulation, 2);
    const std::vector<sim::ObjectInfo> near = get_balls(simulation);
    const std::vector<sim::ColumnContents> columns = simulation.get_objects().get_column_contents();
    put_at(simulation, far);
    expect(near.size() == 1 && columns.size() == 1 && get_balls(simulation).empty(),
           "a column does not go to rest with nobody near");
    // A simulation with no storage only gets the ball back if it is given the
    // column.
    sim::Simulation following = make_simulation();
    following.set_storage(sim::get_empty_storage());
    expect(following.restore(simulation.save()) && following.hash() == simulation.hash(),
           "a simulation without the column at rest is not the same as one with it");
    put_at(simulation, get_middle());
    const std::vector<sim::ObjectInfo> back = get_balls(simulation);
    expect(back.size() == 1 && back.front().id == near.front().id,
           "a column does not wake up with the object that it had");
    put_at(following, get_middle());
    expect(get_balls(following).empty(), "a simulation without storage has an object from it");
    put_at(following, far);
    static_cast<void>(following.remove_character(kWho));
    following.add_character(kWho, get_middle());
    for (const sim::ColumnContents& column : columns) {
        following.load_column(column);
    }
    run_ticks(following, 2);
    expect(is_only_with(following, {}), "a simulation does not have the object that it was given");
}

} // namespace

bool check_objects() {
    Expect expect;
    check_ownership(expect);
    check_putting_down(expect);
    check_resting_columns(expect);
    // Two inputs merged into one tick, and a predicted input.
    const sim::Input pushed = sim::make_push_input(1.0F, 0.0F);
    const sim::Input both = sim::merge_inputs(sim::make_input({sim::kUseControl}), pushed);
    expect(sim::find_control(both, sim::kUseControl) != nullptr &&
               sim::get_control(both, sim::kMoveControl).x == 1.0F &&
               sim::merge_inputs(pushed, sim::Input{}) == pushed &&
               sim::predict_input(both) == both,
           "a short press is lost when two inputs are merged, or a held control is let go by a "
           "prediction");
    sim::Input full;
    sim::Input other_full;
    for (std::size_t number = 0; number < sim::kMaxControls; ++number) {
        sim::push_control(full, std::format("a{}", number));
        sim::push_control(other_full, std::format("b{}", number));
    }
    sim::Input read;
    const sim::Input merged = sim::merge_inputs(full, other_full);
    expect(sim::decode(sim::encode(merged), read) && read == other_full,
           "two merged inputs have more controls than another machine accepts");
    const std::vector<world::Piece> floor = make_floor();
    bool good = check_competing_turns(floor, get_middle());
    good = check_character_object(floor, get_middle()) && good;
    good = check_refused_requests(floor, get_middle()) && good;
    good = check_collisions(floor, get_middle()) && good;
    good = check_low_body(floor, get_middle()) && good;
    good = check_changing_body(floor, get_middle()) && good;
    good = check_turned_bodies(floor, get_middle()) && good;
    good = check_flush_walls() && good;
    good = check_longest_tick() && good;
    return good && expect.is_good();
}

} // namespace simcheck
