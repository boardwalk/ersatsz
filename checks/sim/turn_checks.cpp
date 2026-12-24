#include "turn_checks.h"

#include "chance/chance.h"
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
                static_cast<void>(turn.make("pile", *place, {{"coins", 5.0}}));
                static_cast<void>(turn.make("grabber", *place, {}));
                static_cast<void>(turn.make("grabber", *place, {}));
            }
        }
    }
};

// Remembers the way a character near it faces, and tries to destroy it.
class Meddler final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        for (const sim::ObjectId other : turn.find_near(4.0F)) {
            const std::optional<sim::ObjectInfo> seen = turn.find_object(other);
            if (!seen || seen->kind != sim::kCharacterKind) {
                continue;
            }
            if (const sim::Value* facing = turn.get_value(other, sim::kFacing);
                facing != nullptr && turn.get_value(turn.get_self(), "seen") == nullptr) {
                turn.set_value("seen", *facing);
            } else {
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
    sim::Kinds kinds = game::load_kinds();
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
    const std::vector<sim::ObjectInfo> all = simulation.get_objects();
    const auto found = std::ranges::find(all, kWho, &sim::ObjectInfo::id);
    const world::Position feet = simulation.get_character(kWho).feet;
    const bool is_object = found != all.end() && found->kind == sim::kCharacterKind &&
                           found->owner == 0 && world::get_offset(at, feet).z > 0.1F &&
                           std::abs(world::get_offset(found->position, feet).z) < 0.001F;
    const bool stays =
        simulation.has_character(kWho) && faces_south(simulation.get_value(meddler.id, "seen"));
    sim::CharacterObjects left = simulation.remove_character(kWho);
    const bool leaves =
        left.character.id == kWho &&
        faces_south(sim::find_value(left.character.values, sim::kFacing)) &&
        std::ranges::none_of(simulation.get_objects(), sim::is_character, &sim::ObjectInfo::id);
    left.character.position = world::add_offset(at, {20.0F, 0.0F, 0.0F});
    simulation.add_character(std::move(left));
    steps(2);
    sim::Simulation again(floor, {}, {}, {}, game::load_kinds());
    const bool returns = faces_south(simulation.get_value(kWho, sim::kFacing)) &&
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

bool check_swing(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    simulation.add_character(kWho, at);
    const sim::ObjectId before = sim::IdAllocator::kFirstId + 5;
    const sim::ObjectId behind = before + 1;
    const auto make_baddie = [&](sim::ObjectId id, float east) {
        return sim::Object{
            .id = id,
            .kind = "baddie",
            .owner = 0,
            .position = world::normalize(world::add_offset(at, {east, 0.0F, 0.0F})),
            .values = {{"walks", true}},
            .velocity = {},
        };
    };
    const world::Position here = world::normalize(at);
    simulation.load_column({
        .column = {here.sector.x, 0, here.sector.z},
        .values = {},
        .objects = {make_baddie(before, 1.5F), make_baddie(behind, -1.5F)},
    });
    const auto steps = [&](int ticks, bool held) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation.step({{kWho, held ? sim::make_input({"slot_1"}) : sim::Input{}}});
        }
    };
    const auto has = [&](sim::ObjectId id) {
        return std::ranges::contains(simulation.get_objects(), id, &sim::ObjectInfo::id);
    };
    const auto is_swinging = [&] { return simulation.get_value(kWho, "swing") != nullptr; };
    // The character faces east, where it was put.
    steps(4, false);
    const bool waits = has(before) && has(behind) && !is_swinging();
    steps(3, true);
    const bool swings = is_swinging() && has(before);
    steps(9, true);
    const bool hits = !has(before) && has(behind);
    // Holding the button does not swing again, but pressing it again does.
    steps(30, true);
    const bool ends = !is_swinging();
    steps(1, false);
    steps(2, true);
    const bool again = is_swinging();
    if (!waits || !swings || !hits || !ends || !again) {
        std::println(stderr,
                     "ersatsz-simcheck: a swing does not hurt only what is in front, once for "
                     "each press: waits {}, swings {}, hits {}, ends {}, again {}",
                     waits, swings, hits, ends, again);
        return false;
    }
    return true;
}

namespace {

// Each part is from -1 to 1.
world::Vec3 choose_vector(chance::Stream& stream) {
    const auto choose_part = [&] { return (stream.choose_fraction() * 2.0F) - 1.0F; };
    const float x = choose_part();
    const float y = choose_part();
    return {x, y, choose_part()};
}

sim::Input choose_input(chance::Stream& stream) {
    sim::Input input;
    for (const sim::Control& control : sim::make_sample_input().controls) {
        if (stream.choose_below(3) == 0) {
            sim::set_control(input, control.name, choose_vector(stream));
        }
    }
    return input;
}

// Any object there is, or an id that nothing has.
sim::ObjectRef choose_object(chance::Stream& stream, const sim::Simulation& simulation) {
    const std::vector<sim::ObjectInfo> all = simulation.get_objects();
    const std::size_t index = stream.choose_below(static_cast<std::uint32_t>(all.size()) + 2);
    if (index < all.size()) {
        return {.id = all[index].id};
    }
    return {.id = index == all.size() ? 987654321U : std::numeric_limits<sim::ObjectId>::max()};
}

sim::Value choose_value(chance::Stream& stream, const sim::Simulation& simulation,
                        sim::ValueType type) {
    switch (type) {
    case sim::ValueType::Boolean:
        return stream.choose_below(2) == 0;
    case sim::ValueType::Number:
        return static_cast<double>(stream.choose_fraction()) *
               std::pow(10.0, stream.choose_below(300));
    case sim::ValueType::String:
        return std::string(stream.choose_below(256), 'x');
    case sim::ValueType::Vector:
        return choose_vector(stream) * 1.0e30F;
    case sim::ValueType::Object:
        return choose_object(stream, simulation);
    }
    return {};
}

// Sometimes changes the player's modes, and sends some of the requests that
// their character accepts. Returns how many it sent.
std::size_t send_random_requests(chance::Stream& stream, sim::Simulation& simulation,
                                 sim::CharacterId player, const sim::RequestTypes& requests) {
    if (stream.choose_below(200) == 0) {
        simulation.set_modes(player, stream.choose_below(4) == 0 ? sim::kFlying : 0);
    }
    std::size_t sent = 0;
    for (const auto& [name, types] : requests) {
        sim::Values values;
        for (const auto& [value, type] : types) {
            sim::set_value(values, value, choose_value(stream, simulation, type));
        }
        if (stream.choose_below(4) == 0 && simulation.send_request(player, name, values)) {
            sent += 1;
        }
    }
    return sent;
}

bool check_refused_requests(const std::vector<world::Piece>& floor, const world::Position& at) {
    sim::Simulation simulation(floor, {}, {}, {}, game::load_kinds());
    simulation.add_character(kWho, at);
    const sim::Value object = sim::ObjectRef{.id = 5000};
    const std::vector<std::pair<std::string, sim::Values>> wrong = {
        {"hurt", {{"object", object}}},
        {"use", {}},
        {"use", {{"object", 5.0}}},
        {"use", {{"object", sim::ObjectRef{}}}},
        {"use", {{"thing", object}}},
        {"use", {{"from", object}, {"object", object}}},
        {"use", {{"object", object}, {"object", object}}},
    };
    const bool refuses = std::ranges::none_of(wrong, [&](const auto& each) {
        return simulation.send_request(kWho, each.first, each.second);
    });
    const sim::RequestTypes numbers = {{"set", {{"to", sim::ValueType::Number}}}};
    const auto takes = [&](double number) {
        return sim::is_valid_request(numbers, "set", {{"to", number}});
    };
    return refuses && simulation.send_request(kWho, "use", {{"object", object}}) && takes(1.0) &&
           !takes(std::numeric_limits<double>::infinity()) &&
           !takes(std::numeric_limits<double>::quiet_NaN());
}

} // namespace

bool check_any_input(const std::vector<world::Piece>& floor, const world::Position& at) {
    if (!check_refused_requests(floor, at)) {
        std::println(stderr, "ersatsz-simcheck: a character accepts the wrong requests");
        return false;
    }
    constexpr int kTicks = 6000;
    constexpr int kRefillTicks = 300;
    const std::vector<sim::CharacterId> players = {kWho, kWho + 1};
    sim::Kinds kinds = game::load_kinds();
    const sim::RequestTypes requests = kinds.at("character")->get_request_types();
    sim::Simulation simulation(floor, {}, {}, {}, std::move(kinds));
    for (const sim::CharacterId player : players) {
        simulation.add_character(player, at);
    }
    chance::Stream stream(1);
    const auto lay = [&](std::string kind, sim::Values values) {
        const world::Vec3 off = choose_vector(stream) * 4.0F;
        const game::PartitionMessage message = game::make_object_message(
            std::move(kind), world::add_offset(at, {off.x, 0.0F, off.z}), std::move(values));
        simulation.send_to_partition(message.at, message.name, message.values);
    };
    std::size_t sent = 0;
    for (int tick = 0; tick < kTicks; ++tick) {
        if (tick % kRefillTicks == 0) {
            lay("baddie", {{"walks", true}});
            lay("key", {{"lock", 1.0}});
            lay("door", {{"lock", 1.0}, {"box", world::Vec3(1.0F, 3.0F, 1.0F)}});
        }
        sim::Inputs inputs;
        for (const sim::CharacterId player : players) {
            inputs[player] = choose_input(stream);
            sent += send_random_requests(stream, simulation, player, requests);
        }
        simulation.step(inputs);
    }
    if (requests.empty() || sent < kTicks / 4) {
        std::println(stderr, "ersatsz-simcheck: only {} random requests were accepted", sent);
        return false;
    }
    return true;
}

} // namespace simcheck
