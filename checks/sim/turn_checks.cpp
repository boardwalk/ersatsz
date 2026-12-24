#include "turn_checks.h"

#include "sim/ids.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <optional>
#include <print>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;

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
                turn.set_value(turn.get_self(), "coins",
                               get_number(turn.get_value(turn.get_self(), "coins")) +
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
                static_cast<void>(turn.make("pile", *place, {{"coins", 5.0}}));
                static_cast<void>(turn.make("grabber", *place, {}));
                static_cast<void>(turn.make("grabber", *place, {}));
            }
        }
    }
};

// Marks each character near it, and tries to destroy those that it has marked.
class Meddler final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(4.0F)) {
            const std::optional<sim::ObjectInfo> seen = turn.find_object(other);
            if (!seen || seen->kind != sim::kCharacterKind) {
                continue;
            }
            if (turn.get_value(other, "marked") == nullptr) {
                turn.set_value(other, "marked", true);
            } else {
                turn.set_value(other, "marked_again", true);
                turn.destroy(other);
            }
        }
    }
};

} // namespace

bool check_competing_turns(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Kinds kinds;
    kinds.emplace("partition", std::make_unique<Setting>());
    kinds.emplace("pile", std::make_unique<Pile>());
    kinds.emplace("grabber", std::make_unique<Grabber>());
    sim::Simulation simulation(floor, {}, {}, {}, std::move(kinds));
    simulation.send_to_partition(at, "set", {{"at", at}});
    simulation.add_character(kWho, at);
    for (int tick = 0; tick < 4; ++tick) {
        simulation.step({});
    }
    double coins = 0.0;
    std::size_t piles = 0;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        coins += get_number(simulation.get_value(object.id, "coins"));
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
    sim::Kinds kinds;
    kinds.emplace("meddler", std::make_unique<Meddler>());
    sim::Simulation simulation(floor, {}, {}, {}, std::move(kinds));
    simulation.add_character(kWho, at);
    const world::Position beside = world::normalize(world::add_offset(at, {1.5F, 0.0F, 0.0F}));
    const sim::Object meddler{
        .id = sim::IdAllocator::kFirstId + 5,
        .kind = "meddler",
        .owner = 0,
        .position = beside,
        .values = {},
        .velocity = {},
    };
    simulation.load_column({
        .column = {beside.sector.x, 0, beside.sector.z},
        .values = {},
        .objects = {meddler},
    });
    const auto steps = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation.step({{kWho, {.move_z = 127}}});
        }
    };
    const auto is_marked = [&](std::string_view name) {
        const sim::Value* value = simulation.get_value(kWho, name);
        return value != nullptr && std::get_if<bool>(value) != nullptr;
    };
    steps(6);
    const std::vector<sim::ObjectInfo> all = simulation.get_objects();
    const auto found = std::ranges::find(all, kWho, &sim::ObjectInfo::id);
    const world::Position feet = simulation.get_character(kWho).feet;
    const bool is_object = found != all.end() && found->kind == sim::kCharacterKind &&
                           found->owner == 0 && world::get_offset(at, feet).z > 0.1F &&
                           std::abs(world::get_offset(found->position, feet).z) < 0.001F;
    const bool stays =
        simulation.has_character(kWho) && is_marked("marked") && !is_marked("marked_again");
    sim::CharacterObjects left = simulation.remove_character(kWho);
    const bool leaves =
        left.character.id == kWho && sim::find_value(left.character.values, "marked") != nullptr &&
        std::ranges::none_of(simulation.get_objects(), sim::is_character, &sim::ObjectInfo::id);
    left.character.position = world::add_offset(at, {20.0F, 0.0F, 0.0F});
    simulation.add_character(std::move(left));
    steps(2);
    sim::Simulation again(floor, {}, {}, {}, {});
    const bool returns = is_marked("marked") && again.restore(simulation.save()) &&
                         again.hash() == simulation.hash();
    if (!is_object || !stays || !leaves || !returns) {
        std::println(stderr,
                     "ersatsz-simcheck: a character is not an object that keeps its values and "
                     "that only the host removes: an object {}, stays {}, leaves {}, returns {}",
                     is_object, stays, leaves, returns);
        return false;
    }
    return true;
}

} // namespace simcheck
