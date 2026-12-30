#include "turn_checks.h"
#include "common/scripts.h"

#include "game/object_messages.h"
#include "sim/ids.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};

// Zero if there is no number.
double get_number(const sim::Value* carried) {
    const double* number = carried != nullptr ? std::get_if<double>(carried) : nullptr;
    return number != nullptr ? *number : 0.0;
}

// A pile of coins, grabbers that take any pile near them, and a partition that
// makes one pile and two grabbers.
class Pile final : public sim::Kind {
public:
    void step(sim::Turn& /*turn*/) const override {}
};

class Grabber final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(4.0F)) {
            const std::optional<sim::ObjectInfo> seen = turn.find_object(other);
            if (seen && seen->kind == "pile") {
                turn.set_value("coins", get_number(turn.get_value(turn.get_self(), "coins")) +
                                            get_number(turn.get_value(other, "coins")));
                turn.destroy(other);
            }
        }
    }
};

class Setting final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::Message& message : turn.get_messages()) {
            const sim::Value* at = sim::find_value(message.values, "at");
            if (const auto* place = at != nullptr ? std::get_if<world::Position>(at) : nullptr) {
                static_cast<void>(turn.make("pile", *place, {{"coins", 5.0}}, {}, {}));
                static_cast<void>(turn.make("grabber", *place, {}, {}, {}));
                static_cast<void>(turn.make("grabber", *place, {}, {}, {}));
            }
        }
    }
};

// Remembers that a character near it faces south, and tries to destroy it.
class Meddler final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(4.0F)) {
            const std::optional<sim::ObjectInfo> seen = turn.find_object(other);
            if (!seen || seen->kind != sim::kCharacterKind) {
                continue;
            }
            const world::Vec3 forward = world::get_forward(seen->orientation);
            if (forward.z > 0.5F && turn.get_value(turn.get_self(), "seen") == nullptr) {
                turn.set_value("seen", forward);
            } else {
                turn.destroy(other);
            }
        }
    }
};

} // namespace

bool check_competing_turns(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Kinds kinds;
    kinds.by_name.emplace("partition", std::make_unique<Setting>());
    kinds.by_name.emplace("pile", std::make_unique<Pile>());
    kinds.by_name.emplace("grabber", std::make_unique<Grabber>());
    sim::Simulation simulation(floor, {}, {}, std::move(kinds));
    simulation.send_to_partition(at, "set", {{"at", at}});
    simulation.add_character(kWho, at);
    for (int tick = 0; tick < 4; ++tick) {
        simulation.step({});
    }
    double coins = 0.0;
    std::size_t piles = 0;
    for (const sim::ObjectInfo& object : simulation.get_objects().collect_infos()) {
        coins += get_number(simulation.get_objects().get_value(object.id, "coins"));
        piles += object.kind == "pile" ? 1 : 0;
    }
    if (piles != 0 || coins != 5.0) {
        std::println(stderr,
                     "ersatsz-simcheck: two characters took one pile of 5 coins in the same tick, "
                     "which left {} piles and {:.0f} coins",
                     piles, coins);
        return false;
    }
    return true;
}

bool check_character_object(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Kinds kinds = check::load_kinds();
    kinds.by_name.emplace("meddler", std::make_unique<Meddler>());
    sim::Simulation simulation(floor, {}, {}, std::move(kinds));
    simulation.add_character(kWho, at);
    const world::Position beside = world::normalize(world::add_offset(at, {1.5F, 0.0F, 0.0F}));
    const sim::Object meddler{
        .id = sim::IdAllocator::kFirstId + 5,
        .kind = "meddler",
        .owner = {},
        .position = beside,
        .values = {},
        .velocity = {},
        .orientation = {},
        .angular_velocity = {},
    };
    simulation.load_column({
        .column = {beside.sector.x, 0, beside.sector.z},
        .values = {},
        .objects = {meddler},
    });
    const auto steps = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation.step({{kWho, sim::make_push_input(0.0F, 1.0F)}});
        }
    };
    // It faces south, the way it walks.
    const auto faces_south = [](const sim::Value* facing) {
        const auto* way = facing != nullptr ? std::get_if<world::Vec3>(facing) : nullptr;
        return way != nullptr && way->z > 0.99F;
    };
    steps(6);
    // A turn cannot change an object that changed itself in the same tick, so
    // the character also rests.
    for (int tick = 0; tick < 30; ++tick) {
        simulation.step({});
    }
    const std::vector<sim::ObjectInfo> all = simulation.get_objects().collect_infos();
    const auto found = std::ranges::find(all, kWho, &sim::ObjectInfo::id);
    const world::Position feet = simulation.get_body(kWho).feet;
    const bool is_object = found != all.end() && found->kind == sim::kCharacterKind &&
                           !found->owner && world::get_offset(at, feet).z > 0.1F &&
                           std::abs(world::get_offset(found->position, feet).z) < 0.001F;
    const bool stays = simulation.has_body(kWho) &&
                       faces_south(simulation.get_objects().get_value(meddler.id, "seen"));
    sim::CharacterObjects left = simulation.remove_character(kWho);
    const bool leaves = left.character.id == kWho &&
                        world::get_forward(left.character.orientation).z > 0.99F &&
                        std::ranges::none_of(simulation.get_objects().collect_infos(),
                                             sim::is_character, &sim::ObjectInfo::id);
    left.character.position = world::add_offset(at, {20.0F, 0.0F, 0.0F});
    simulation.add_character(std::move(left));
    steps(2);
    sim::Simulation again(floor, {}, {}, check::load_kinds());
    const bool returns = world::get_forward(simulation.get_body(kWho).orientation).z > 0.99F &&
                         again.restore(simulation.save()) && again.hash() == simulation.hash();
    if (!is_object || !stays || !leaves || !returns) {
        std::println(stderr,
                     "ersatsz-simcheck: a character is not an object that keeps its values and "
                     "that only the host removes: an object {}, stays {}, leaves {}, returns {}",
                     is_object, stays, leaves, returns);
        return false;
    }
    return true;
}

bool check_refused_requests(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, check::load_kinds());
    simulation.add_character(kWho, at);
    const sim::Value object = sim::ObjectId{5000};
    const std::vector<std::pair<std::string, sim::Values>> wrong = {
        {"give", {{"object", object}}},
        {"drop", {}},
        {"drop", {{"object", 5.0}}},
        {"drop", {{"object", sim::ObjectId{}}}},
        {"drop", {{"thing", object}}},
        {"drop", {{"from", object}, {"object", object}}},
        {"drop", {{"object", object}, {"object", object}}},
    };
    const bool refuses = std::ranges::none_of(wrong, [&](const auto& each) {
        return simulation.send_request(kWho, each.first, each.second);
    });
    const sim::RequestTypes numbers = {{"set", {{"to", sim::ValueType::Number}}}};
    const auto takes = [&](double number) {
        return sim::is_valid_request(numbers, "set", {{"to", number}});
    };
    const bool is_right = refuses && simulation.send_request(kWho, "drop", {{"object", object}}) &&
                          takes(1.0) && !takes(std::numeric_limits<double>::infinity()) &&
                          !takes(std::numeric_limits<double>::quiet_NaN());
    if (!is_right) {
        std::println(stderr, "ersatsz-simcheck: a character accepts the wrong requests");
    }
    return is_right;
}

namespace {

std::vector<sim::ObjectInfo> find_objects(const sim::Simulation& simulation,
                                          std::string_view kind) {
    std::vector<sim::ObjectInfo> objects = simulation.get_objects().collect_infos();
    std::erase_if(objects, [&](const sim::ObjectInfo& object) { return object.kind != kind; });
    return objects;
}

} // namespace

bool check_moving_objects() {
    constexpr int kTicks = 600;
    // A hall across the line between two columns, with a wall at its east end.
    const world::Cell base(world::kSectorCells - 20, 40, 100);
    const auto make_box = [&](world::Cell low, world::Cell size) {
        return world::make_grid_piece(world::Shape::Box, {.low = base + low, .size = size},
                                      world::Surface::Stone, world::Side::East);
    };
    const std::vector<world::Piece> hall = {
        make_box({0, -2, 0}, {80, 2, 20}),
        make_box({78, 0, 0}, {2, 8, 20}),
        make_box({0, 0, 0}, {2, 8, 20}),
    };
    const auto make_simulation = [&] { return sim::Simulation(hall, {}, {}, check::load_kinds()); };
    const auto add = [&](sim::Simulation& to, std::string kind, world::Cell cell,
                         sim::Values values) {
        const game::PartitionMessage message = game::make_object_message(
            std::move(kind), world::make_position(base + cell), std::move(values));
        to.send_to_partition(message.at, message.name, message.values);
    };
    sim::Simulation simulation = make_simulation();
    // It stands in the walker's way, and an arrow's.
    simulation.add_character(kWho, world::make_position(base + world::Cell(60, 0, 6)));
    add(simulation, "walker", {8, 0, 6}, {});
    for (const std::int32_t south : {6, 14}) {
        add(simulation, "arrow", {16, 2, south},
            {{"motion", world::Vec3(6.0F, 0.0F, 0.0F)}, {"needs_ground", true}});
    }
    std::vector<sim::Snapshot> saved;
    std::vector<std::size_t> arrows;
    for (int tick = 0; tick < kTicks; ++tick) {
        saved.push_back(simulation.save());
        simulation.step({});
        arrows.push_back(find_objects(simulation, "arrow").size());
    }
    const std::vector<sim::ObjectInfo> walkers = find_objects(simulation, "walker");
    // One arrow hits the character after 21.5 metres, and the other the wall after 31.
    const bool goes =
        walkers.size() == 1 && arrows.at(190) == 2 && arrows.at(260) == 1 && arrows.back() == 0 &&
        get_number(simulation.get_objects().get_value(walkers.front().id, "hits")) > 0.0;
    bool same = true;
    for (std::size_t from = 0; from < saved.size(); from += 50) {
        // A new partition, and one that goes back.
        sim::Simulation fresh = make_simulation();
        sim::Simulation back = make_simulation();
        same = back.restore(saved.back()) && same;
        for (sim::Simulation* each : {&fresh, &back}) {
            same = each->restore(saved.at(from)) && same;
            for (std::size_t tick = from; tick < saved.size(); ++tick) {
                each->step({});
            }
            same = same && each->hash() == simulation.hash();
        }
    }
    if (!goes || !same) {
        std::println(stderr,
                     "ersatsz-simcheck: objects that move do not go where they should ({}), or go "
                     "elsewhere after going back to an earlier tick ({})",
                     goes, same);
        return false;
    }
    return true;
}

} // namespace simcheck
