#include "combat_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;
constexpr sim::CharacterId kOther = 2;
constexpr double kFullHealth = 50.0;
constexpr int kSecond = sim::kTicksPerSecond;

// One character on level ground, and a second floor far to the east.
class Arena {
public:
    Arena() : simulation_(make_floors(), {}, {}, game::load_kinds()) {
        simulation_.add_character(kWho, start_);
    }

    void step(int ticks, const sim::Input& input = {}) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation_.step({{kWho, input}}, {.characters_collide = true});
        }
    }
    // Lets world time pass, as while the world is closed.
    void wait(int ticks) {
        simulation_.set_tick(simulation_.get_tick() + static_cast<std::uint64_t>(ticks));
        step(2);
    }
    void add_other(world::Vec3 offset) {
        simulation_.add_character(kOther, world::normalize(get_place(offset)));
    }
    // Both characters hold it, for one tick.
    void push_both(std::string_view name) {
        step(1);
        const sim::Input input = sim::make_input({name});
        simulation_.step({{kWho, input}, {kOther, input}}, {.characters_collide = true});
    }
    void drop(sim::ObjectId object) {
        static_cast<void>(
            simulation_.send_request(kWho, "drop", {{"object", sim::ObjectRef{.id = object}}}));
    }
    // Holds it for one tick.
    void push_button(std::string_view name) {
        step(1);
        step(1, sim::make_input({name}));
    }
    void add_object(std::string kind, world::Vec3 offset, sim::Values values = {}) {
        const game::PartitionMessage message = game::make_object_message(
            std::move(kind), world::normalize(get_place(offset)), std::move(values));
        simulation_.send_to_partition(message.at, message.name, message.values);
    }
    void remove_site(double site) {
        simulation_.send_to_partition(start_, "remove_site_objects", {{"site", site}});
    }
    // Offsets are from the start.
    void move_character(world::Vec3 offset) {
        sim::CharacterObjects objects = simulation_.remove_character(kWho);
        objects.character.position = world::normalize(get_place(offset));
        simulation_.add_character(std::move(objects));
    }

    [[nodiscard]] double get_number(sim::ObjectId id, std::string_view name) const {
        const sim::Value* value = simulation_.get_value(id, name);
        const double* number = value != nullptr ? std::get_if<double>(value) : nullptr;
        return number != nullptr ? *number : 0.0;
    }
    [[nodiscard]] double get_health() const {
        return get_number(kWho, "health");
    }
    [[nodiscard]] const world::Position& get_start() const {
        return start_;
    }
    [[nodiscard]] world::Vec3 get_feet() const {
        return world::get_offset(start_, simulation_.get_character(kWho).feet);
    }
    // Finds a living one, or a dead one.
    [[nodiscard]] std::optional<sim::ObjectInfo> find_baddie(bool dead = false) const {
        for (const sim::ObjectInfo& each : simulation_.get_objects()) {
            if (each.kind == "baddie" &&
                dead == (simulation_.get_value(each.id, "health") != nullptr &&
                         get_number(each.id, "health") <= 0.0)) {
                return each;
            }
        }
        return std::nullopt;
    }
    // The amount in each pile of coins that someone holds.
    [[nodiscard]] std::vector<double> get_coins(sim::ObjectId holder) const {
        std::vector<double> amounts;
        for (const sim::ObjectInfo& each : simulation_.get_objects()) {
            if (each.kind == "coins" && each.owner == holder) {
                amounts.push_back(get_number(each.id, "amount"));
            }
        }
        return amounts;
    }
    // The distance of the baddie from an offset, or -1 without a baddie.
    [[nodiscard]] float measure_baddie(world::Vec3 from) const {
        const std::optional<sim::ObjectInfo> baddie = find_baddie();
        if (!baddie) {
            return -1.0F;
        }
        const world::Vec3 to = world::get_offset(start_, baddie->position) - from;
        return std::hypot(to.x, to.z);
    }
    // Attacks until the baddie is dead.
    int count_attacks_to_kill() {
        int attacks = 0;
        while (find_baddie() && attacks < 10) {
            push_button("slot_1");
            step(kSecond / 2);
            attacks += 1;
        }
        return attacks;
    }
    [[nodiscard]] const sim::Simulation& get_simulation() const {
        return simulation_;
    }

private:
    [[nodiscard]] world::Position get_place(world::Vec3 offset) const {
        return world::add_offset(start_, offset);
    }
    static std::vector<world::Piece> make_floors() {
        const auto make_floor = [](world::Cell low) {
            return world::make_grid_piece(world::Shape::Box, {.low = low, .size = {200, 2, 60}},
                                          world::Surface::Stone, world::Side::East);
        };
        return {
            make_floor(kBase + world::Cell(-20, -2, -30)),
            make_floor(kBase + world::Cell(1980, -2, -30)),
        };
    }

    static constexpr world::Cell kBase{100, 40, 100};
    world::Position start_ = world::make_position(kBase);
    sim::Simulation simulation_;
};

// On the second floor.
constexpr world::Vec3 kFar(1010.0F, 0.0F, 0.0F);

void check_death(Expect& expect) {
    Arena arena;
    arena.step(10);
    expect(arena.get_health() == kFullHealth && arena.get_number(kWho, "max_health") == kFullHealth,
           "a character does not start with full health");
    arena.add_object("baddie", kFar + world::Vec3(1.2F, 0.0F, 0.0F), {{"walks", true}});
    arena.move_character(kFar);
    // From the first harm to the last.
    int harmed = 0;
    double lowest = kFullHealth;
    for (int tick = 0; tick < 20 * kSecond && arena.get_feet().x > 500.0F; ++tick) {
        arena.step(1);
        harmed += arena.get_health() < kFullHealth ? 1 : 0;
        lowest = std::min(lowest, arena.get_health());
    }
    expect(lowest == 5.0 && harmed > 8 * kSecond && harmed < 11 * kSecond,
           "a baddie does not take 5 of 50 points of health each second");
    expect(std::hypot(arena.get_feet().x, arena.get_feet().z) < 0.1F &&
               arena.get_health() == kFullHealth && arena.get_simulation().count_travels(kWho) == 1,
           "a character that dies does not go back to where it started, with full health");
    // Bind elsewhere, holding a key, and die again.
    arena.add_object("bind_point", {6.0F, 0.0F, -0.25F}, {{"box", world::Vec3(0.5F, 1.25F, 0.5F)}});
    arena.add_object("key", {5.0F, 0.0F, 3.0F}, {{"lock", 1.0}});
    arena.move_character({5.0F, 0.0F, 3.0F});
    arena.step(2);
    arena.push_button(sim::kUseControl);
    arena.move_character({5.0F, 0.0F, 0.0F});
    arena.step(2);
    arena.push_button(sim::kUseControl);
    arena.step(2);
    arena.move_character(kFar);
    arena.step(20 * kSecond);
    const world::Vec3 feet = arena.get_feet();
    expect(std::hypot(feet.x - 5.0F, feet.z) < 0.1F &&
               arena.get_simulation().count_travels(kWho) == 2 &&
               arena.get_simulation().get_held_objects(kWho).size() == 1,
           "a character that used a bind point does not go back there with what it holds");
}

void check_healing(Expect& expect) {
    Arena arena;
    arena.add_object("baddie", {1.2F, 0.0F, 0.0F}, {{"walks", true}});
    while (arena.get_health() != 35.0 && arena.get_simulation().get_tick() < 600) {
        arena.step(1);
    }
    arena.move_character(kFar);
    arena.step((5 * kSecond) - 5);
    expect(arena.get_health() == 35.0, "health comes back too soon, or is not lost");
    arena.step(kSecond + 5);
    expect(std::abs(arena.get_health() - 40.0) <= 1.0,
           "5 points of health do not come back a second");
    arena.step(5 * kSecond);
    expect(arena.get_health() == kFullHealth, "health does not come back in full");
}

void check_baddie_life(Expect& expect) {
    Arena arena;
    const world::Vec3 home(1.5F, 0.0F, 0.0F);
    arena.add_object("spawner", home, {{"makes", std::string("baddie")}});
    arena.step(5);
    expect(arena.measure_baddie(home) >= 0.0F, "a spawner does not make a baddie");
    expect(arena.count_attacks_to_kill() == 3, "a baddie does not die after three melee attacks");
    arena.step(298 * kSecond);
    expect(!arena.find_baddie(), "a spawner makes the next baddie too soon");
    arena.step(3 * kSecond);
    expect(arena.find_baddie().has_value(), "a spawner does not make another baddie");
    // Lead it away.
    float furthest = 0.0F;
    for (int metres = 5; metres <= 60; ++metres) {
        arena.move_character({static_cast<float>(metres), 0.0F, 0.0F});
        arena.step(kSecond / 2);
        furthest = std::max(furthest, arena.measure_baddie(home));
    }
    expect(furthest > 15.0F && furthest < 31.0F, "a baddie does not follow, or goes too far");
    arena.step(15 * kSecond);
    const float back = arena.measure_baddie(home);
    expect(back >= 0.0F && back < 1.5F, "a baddie does not go home");
}

// A dead baddie stays for three minutes. It does not move or strike, and nobody
// can walk through it.
void check_dead_baddie(Expect& expect) {
    Arena arena;
    arena.add_object("baddie", {1.5F, 0.0F, 0.0F}, {{"walks", true}});
    // Kill it while it strikes.
    arena.step(60);
    static_cast<void>(arena.count_attacks_to_kill());
    arena.step(kSecond);
    const std::optional<sim::ObjectInfo> body = arena.find_baddie(true);
    if (!body) {
        expect(false, "a dead baddie leaves no body");
        return;
    }
    const auto measure_apart = [&] {
        const std::optional<sim::ObjectInfo> now = arena.find_baddie(true);
        const world::Vec3 to =
            now ? world::get_offset(arena.get_simulation().get_character(kWho).feet, now->position)
                : world::Vec3();
        return std::hypot(to.x, to.z);
    };
    const double health = arena.get_health();
    float nearest = measure_apart();
    for (int tick = 0; tick < 3 * kSecond; ++tick) {
        arena.step(1, sim::make_push_input(1.0F, 0.0F));
        nearest = std::min(nearest, measure_apart());
    }
    arena.step(10 * kSecond);
    const std::optional<sim::ObjectInfo> later = arena.find_baddie(true);
    expect(later && world::get_offset(body->position, later->position) == world::Vec3(),
           "a dead baddie moves");
    expect(arena.get_health() >= health &&
               arena.get_simulation().get_value(body->id, "hit_radius") == nullptr,
           "a dead baddie strikes");
    expect(nearest > 0.6F && nearest < 0.8F, "a character does not stop at a dead baddie");
    arena.step(160 * kSecond);
    expect(arena.find_baddie(true).has_value(), "a dead baddie goes too soon");
    arena.step(10 * kSecond);
    expect(!arena.find_baddie(true), "a dead baddie does not go");
}

void check_loot(Expect& expect) {
    using Amounts = std::vector<double>;
    Arena arena;
    const auto can_use = [&] {
        return arena.get_simulation().find_usable_object(kWho).has_value();
    };
    arena.add_object("baddie", {1.5F, 0.0F, 0.0F}, {{"walks", true}});
    arena.step(5);
    expect(arena.find_baddie().has_value() && !can_use(), "a living baddie can be used");
    arena.push_button(sim::kUseControl);
    arena.step(5);
    expect(arena.get_coins(kWho).empty(), "a living baddie gives its coins away");
    static_cast<void>(arena.count_attacks_to_kill());
    arena.step(5);
    const std::optional<sim::ObjectInfo> body = arena.find_baddie(true);
    expect(body && arena.get_coins(body->id) == Amounts{1.0} && can_use(),
           "a dead baddie has no coins to take");
    arena.push_button(sim::kUseControl);
    arena.step(5);
    expect(body && arena.get_coins(kWho) == Amounts{1.0} && arena.get_coins(body->id).empty(),
           "a dead baddie does not hand over its coins");
    expect(!can_use(), "an empty body can be used");
    arena.add_object("coins", {0.5F, 0.0F, 0.0F}, {{"amount", 3.0}});
    arena.step(5);
    arena.push_button(sim::kUseControl);
    arena.step(5);
    expect(arena.get_coins(kWho) == Amounts{4.0} && arena.get_coins(0).empty(),
           "coins from the ground do not join the pile that a character has");
    for (const sim::ObjectInfo& held : arena.get_simulation().get_held_objects(kWho)) {
        arena.drop(held.id);
    }
    arena.step(5);
    expect(arena.get_coins(kWho).empty() && arena.get_coins(0) == Amounts{4.0},
           "a character cannot drop its coins");
    arena.push_button(sim::kUseControl);
    arena.step(5);
    expect(arena.get_coins(kWho) == Amounts{4.0} && arena.get_coins(0).empty(),
           "a character cannot pick up the coins that it dropped");
}

// Two characters loot one body in the same tick.
void check_shared_loot(Expect& expect) {
    Arena arena;
    arena.add_object("baddie", {1.5F, 0.0F, 0.0F}, {{"walks", true}});
    arena.step(5);
    static_cast<void>(arena.count_attacks_to_kill());
    arena.add_other({0.0F, 0.0F, -0.75F});
    arena.step(5);
    const std::optional<sim::ObjectInfo> body = arena.find_baddie(true);
    expect(body && arena.get_simulation().find_usable_object(kWho) == body->id &&
               arena.get_simulation().find_usable_object(kOther) == body->id,
           "two characters cannot both reach a body");
    arena.push_both(sim::kUseControl);
    arena.step(5);
    std::vector<double> coins = arena.get_coins(kWho);
    coins.append_range(arena.get_coins(kOther));
    expect(coins == std::vector<double>{1.0}, "two characters both get the coins of one body");
}

// Two characters open a chest in the same tick, and one opens it again later.
void check_chest(Expect& expect) {
    Arena arena;
    arena.add_object("chest", {1.2F, 0.0F, -0.5F}, {{"box", world::Vec3(1.0F, 0.75F, 1.0F)}});
    arena.add_other({0.0F, 0.0F, -0.75F});
    arena.step(5);
    const auto can_use = [&] {
        return arena.get_simulation().find_usable_object(kWho).has_value();
    };
    const auto count_coins = [&] {
        std::vector<double> coins = arena.get_coins(kWho);
        coins.append_range(arena.get_coins(kOther));
        return std::accumulate(coins.begin(), coins.end(), 0.0);
    };
    expect(can_use() && count_coins() == 0.0, "a full chest cannot be opened");
    arena.push_both(sim::kUseControl);
    arena.step(5);
    expect(count_coins() == 20.0 && !can_use(),
           "a chest does not give its coins once, and is empty then");
    arena.wait(599 * kSecond);
    expect(!can_use(), "a chest fills up too soon");
    arena.wait(kSecond);
    expect(can_use(), "a chest does not fill up after ten minutes");
    arena.push_button(sim::kUseControl);
    arena.step(5);
    expect(count_coins() == 40.0, "a chest that filled up does not give its coins again");
}

// Of two keys in reach, it is the one ahead, even if the one to the side is nearer.
void check_choice(Expect& expect) {
    Arena arena;
    arena.add_object("key", {0.0F, 0.0F, 0.6F}, {{"lock", 1.0}});
    arena.step(5);
    const std::optional<sim::ObjectId> side = arena.get_simulation().find_usable_object(kWho);
    expect(side && arena.get_number(*side, "lock") == 1.0, "a key to the side cannot be used");
    arena.add_object("key", {0.9F, 0.0F, 0.0F}, {{"lock", 2.0}});
    arena.step(5);
    const std::optional<sim::ObjectId> ahead = arena.get_simulation().find_usable_object(kWho);
    expect(ahead && arena.get_number(*ahead, "lock") == 2.0,
           "a nearer key to the side is chosen over the one ahead");
}

// The time of a spawner goes on while nobody is near and it is asleep.
void check_spawner_away(Expect& expect) {
    const world::Vec3 home(1.5F, 0.0F, 0.0F);
    Arena arena;
    arena.add_object("spawner", home, {{"makes", std::string("baddie")}});
    arena.step(5);
    static_cast<void>(arena.count_attacks_to_kill());
    arena.move_character(kFar);
    arena.step(200 * kSecond);
    arena.move_character({5.0F, 0.0F, 0.0F});
    arena.step(5);
    expect(!arena.find_baddie(), "a spawner does not wait for its time while nobody is near");
    expect(!arena.find_baddie(true), "a dead baddie stays longer while nobody is near");
    arena.move_character(kFar);
    arena.step(100 * kSecond);
    arena.move_character({5.0F, 0.0F, 0.0F});
    arena.step(5);
    expect(arena.find_baddie().has_value(), "a spawner's time stops while nobody is near");
}

// A closed door hides the character, until it is gone. Then the baddie goes with
// the site of its spawner.
void check_sight(Expect& expect) {
    constexpr double kSite = 7.0;
    const world::Vec3 home(6.0F, 0.0F, 0.0F);
    Arena arena;
    arena.add_object("door", {3.0F, 0.0F, -10.0F},
                     {{"box", world::Vec3(0.5F, 4.0F, 20.0F)}, {"lock", 1.0}});
    arena.step(5);
    arena.add_object("spawner", home, {{"makes", std::string("baddie")}, {"site", kSite}});
    arena.step(3 * kSecond);
    const float behind = arena.measure_baddie(home);
    expect(behind >= 0.0F && behind < 0.5F, "a baddie goes after a character behind a door");
    arena.move_character({9.0F, 0.0F, 0.0F});
    arena.step(kSecond);
    expect(arena.measure_baddie(home) > 1.0F, "a baddie does not go after a character in sight");
    arena.remove_site(kSite);
    arena.step(5);
    expect(!arena.find_baddie(), "a baddie stays when the site of its spawner goes");
}

// The floor ends 90 m to the east, and the pit lies 10 m below its edge.
void check_pit(Expect& expect) {
    constexpr float kEdge = 90.0F;
    Arena arena;
    arena.step(5);
    arena.add_object("pit", {kEdge + 10.0F, -10.0F, 0.0F},
                     {{"size", world::Vec3(20.0F, 4.0F, 20.0F)}});
    arena.add_object("baddie", {kEdge - 4.0F, 0.0F, 0.0F}, {{"walks", true}});
    arena.move_character({kEdge + 3.0F, 0.0F, 0.0F});
    bool stays = true;
    float nearest = 100.0F;
    for (int tick = 0; tick < 5 * kSecond; ++tick) {
        arena.step(1);
        nearest = std::min(nearest, arena.measure_baddie({kEdge, 0.0F, 0.0F}));
        const std::optional<sim::ObjectInfo> baddie = arena.find_baddie();
        stays = stays && baddie && world::get_offset(arena.get_start(), baddie->position).y > -0.5F;
        // In the air again, so that the baddie keeps coming.
        if (arena.get_feet().x < 1.0F && tick < 4 * kSecond) {
            arena.move_character({kEdge + 3.0F, 0.0F, 0.0F});
        }
    }
    expect(stays && nearest < 1.0F,
           "a baddie does not come up to the edge of a pit and stop there");
    expect(std::hypot(arena.get_feet().x, arena.get_feet().z) < 0.1F &&
               arena.get_health() == kFullHealth && arena.get_simulation().count_travels(kWho) > 0,
           "a character that falls into a pit does not go back to where it started");
    arena.add_object("baddie", {kEdge + 5.0F, -2.0F, 0.0F}, {{"walks", true}});
    arena.step(3 * kSecond);
    expect(arena.find_baddie(true).has_value(), "a baddie that falls into a pit does not die");
}

} // namespace

bool check_combat() {
    Expect expect;
    check_death(expect);
    check_healing(expect);
    check_baddie_life(expect);
    check_dead_baddie(expect);
    check_loot(expect);
    check_shared_loot(expect);
    check_chest(expect);
    check_choice(expect);
    check_spawner_away(expect);
    check_sight(expect);
    check_pit(expect);
    return expect.is_good();
}

} // namespace simcheck
