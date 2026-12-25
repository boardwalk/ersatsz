#include "ranged_attack_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;
constexpr int kSecond = sim::kTicksPerSecond;
// The way the camera looks down by itself, in degrees.
constexpr float kUsualPitch = 10.0F;
constexpr float kWallAt = 45.0F;

// One character on level ground that is made as it is needed, 20 m west of the
// next column. It attacks to the east, where a wall stands in that column.
class Field {
public:
    Field() : simulation_({}, make_ground, {}, game::load_kinds()) {
        simulation_.add_character(kWho, start_);
        step(5);
    }

    void step(int ticks, const sim::Input& input = {}) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation_.step({{kWho, input}}, {.characters_collide = true});
        }
    }
    void add_object(std::string kind, world::Vec3 offset, sim::Values values) {
        send(game::make_object_message(std::move(kind),
                                       world::normalize(world::add_offset(start_, offset)),
                                       std::move(values)));
    }
    void add_portal(world::Vec3 offset) {
        send(game::make_object_message(world::make_portal_object({
                                           .position = world::add_offset(start_, offset),
                                           .facing = 0,
                                           .to = world::add_offset(start_, {0.0F, 0.0F, 8.0F}),
                                           .quarter_turns = 0,
                                       }),
                                       0));
    }
    // Presses the button for a tick, and goes on until the projectile has left.
    void start_attack(float pitch) {
        sim::Input input = make_aim(pitch);
        sim::push_control(input, "slot_2");
        step(1, input);
        for (int tick = 0; tick < kSecond && !find_projectile(); ++tick) {
            step(1, make_aim(pitch));
        }
    }
    // Returns the projectile's last place before it was gone, or nothing if there is
    // none or it does not end.
    [[nodiscard]] std::optional<world::Vec3> follow_projectile() {
        std::optional<world::Vec3> last;
        for (int tick = 0; tick < 5 * kSecond; ++tick) {
            const std::optional<world::Vec3> now = find_projectile();
            if (!now) {
                return last;
            }
            last = now;
            step(1);
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<world::Vec3> find_projectile() const {
        for (const sim::ObjectInfo& each : simulation_.get_objects()) {
            if (each.kind == "projectile") {
                return world::get_offset(start_, each.position);
            }
        }
        return std::nullopt;
    }
    // The health of each baddie, the nearest first.
    [[nodiscard]] std::vector<double> get_baddie_health() const {
        std::map<float, double> health;
        for (const sim::ObjectInfo& each : simulation_.get_objects()) {
            if (each.kind == "baddie") {
                const sim::Value* value = simulation_.get_value(each.id, "health");
                health[world::get_offset(start_, each.position).x] =
                    value != nullptr ? std::get<double>(*value) : -1.0;
            }
        }
        return {std::from_range, std::views::values(health)};
    }
    [[nodiscard]] sim::Simulation& get_simulation() {
        return simulation_;
    }

    static sim::Input make_aim(float pitch) {
        sim::Input input;
        sim::set_control(input, "camera", {-0.5F, pitch / 180.0F, 0.0F});
        return input;
    }

private:
    static sim::ChunkGround make_ground(world::Cell chunk) {
        const auto make_box = [](world::Cell low, world::Cell size) {
            return world::make_grid_piece(world::Shape::Box, {.low = low, .size = size},
                                          world::Surface::Stone, world::Side::East);
        };
        sim::ChunkGround ground;
        ground.pieces.push_back(
            make_box({chunk.x, kBase.y - 2, chunk.z}, {world::kChunkCells, 2, world::kChunkCells}));
        const std::int32_t wall = kBase.x + static_cast<std::int32_t>(kWallAt * 2.0F);
        if (wall >= chunk.x && wall < chunk.x + world::kChunkCells) {
            ground.pieces.push_back(
                make_box({wall, kBase.y, chunk.z}, {1, 20, world::kChunkCells}));
        }
        return ground;
    }
    void send(game::PartitionMessage message) {
        simulation_.send_to_partition(message.at, std::move(message.name),
                                      std::move(message.values));
    }

    static constexpr world::Cell kBase{world::kSectorCells - 40, 40, 100};
    world::Position start_ = world::make_position(kBase);
    sim::Simulation simulation_;
};

void check_flight(Expect& expect) {
    Field field;
    field.start_attack(kUsualPitch);
    const std::optional<world::Vec3> level = field.follow_projectile();
    expect(level && level->x > 26.0F && level->x < 29.0F && level->y < 0.5F &&
               std::abs(level->z) < 0.1F,
           "a projectile sent the usual way does not land about 28 m ahead");
    field.step(kSecond);
    field.start_attack(0.0F);
    const std::optional<world::Vec3> high = field.follow_projectile();
    expect(high && high->x > kWallAt - 1.0F && high->x < kWallAt && high->y > 2.0F,
           "a projectile does not stop at a wall far from any character");
    field.step(kSecond);
    field.start_attack(-30.0F);
    const std::optional<world::Vec3> steep = field.follow_projectile();
    expect(steep && steep->y > 10.0F && std::hypot(steep->x, steep->y) < 50.0F,
           "a projectile does not end after 50 m");
}

// Two baddies in a line, too far away to see the character.
void check_hits(Expect& expect) {
    using Health = std::vector<double>;
    Field field;
    field.add_object("baddie", {17.0F, 0.0F, 0.0F}, {{"walks", true}});
    field.add_object("baddie", {20.0F, 0.0F, 0.0F}, {{"walks", true}});
    field.step(5);
    field.start_attack(kUsualPitch);
    const std::optional<world::Vec3> hit = field.follow_projectile();
    field.step(2);
    expect(hit && hit->x > 15.5F && hit->x < 17.0F &&
               field.get_baddie_health() == Health{20.0, 30.0},
           "a projectile does not hurt only the first baddie in its way");
    // Thinner than the way that a projectile goes in a tick.
    field.add_object("door", {10.0F, 0.0F, -5.0F},
                     {{"box", world::Vec3(0.05F, 4.0F, 10.0F)}, {"lock", 1.0}});
    field.step(kSecond);
    field.start_attack(kUsualPitch);
    const std::optional<world::Vec3> stopped = field.follow_projectile();
    field.step(2);
    expect(stopped && stopped->x > 9.0F && stopped->x < 10.0F &&
               field.get_baddie_health() == Health{20.0, 30.0},
           "a closed door does not stop a projectile");
    field.add_portal({5.0F, 0.0F, 0.0F});
    field.step(kSecond);
    field.start_attack(kUsualPitch);
    const std::optional<world::Vec3> entered = field.follow_projectile();
    expect(entered && entered->x > 4.0F && entered->x < 5.0F,
           "a portal does not stop a projectile");
}

// The projectile is as wide as a melee attack for a baddie, and thinner for a wall.
void check_width(Expect& expect) {
    Field field;
    field.add_object("baddie", {17.0F, 0.0F, 0.6F}, {{"walks", true}});
    field.add_object("door", {5.0F, 0.0F, 0.3F},
                     {{"box", world::Vec3(0.5F, 4.0F, 5.0F)}, {"lock", 1.0}});
    field.step(5);
    field.start_attack(kUsualPitch);
    const std::optional<world::Vec3> hit = field.follow_projectile();
    field.step(2);
    expect(hit && hit->x > 15.0F && field.get_baddie_health() == std::vector{20.0},
           "a projectile does not pass close to a wall and hit a baddie beside its way");
}

// Presses a button again and again for four seconds, and counts what starts.
int count_attacks(Field& field, std::string_view button, std::string_view value) {
    int attacks = 0;
    bool before = false;
    for (int tick = 0; tick < 4 * kSecond; ++tick) {
        sim::Input input = Field::make_aim(kUsualPitch);
        if (tick % 2 == 0) {
            sim::push_control(input, button);
        }
        field.step(1, input);
        const bool now = field.get_simulation().get_value(kWho, value) != nullptr;
        attacks += now && !before ? 1 : 0;
        before = now;
    }
    return attacks;
}

void check_pace(Expect& expect) {
    Field field;
    const int attacks = count_attacks(field, "slot_2", "ranged_attack");
    expect(attacks == 5, "a ranged attack does not start every 0.8 seconds");
    field.step(kSecond);
    sim::Input both = Field::make_aim(kUsualPitch);
    sim::push_control(both, "slot_2");
    field.step(1, both);
    field.step(1);
    field.step(1, sim::make_input({"slot_1"}));
    expect(field.get_simulation().get_value(kWho, "melee_attack") == nullptr,
           "a melee attack starts before the projectile has left");
    field.step(kSecond / 4);
    field.step(1, sim::make_input({"slot_1"}));
    expect(field.get_simulation().get_value(kWho, "melee_attack") != nullptr,
           "a melee attack cannot start once the projectile has left");
}

// Goes back to each tick of a flight, and gets the same result again, also in a
// simulation that never saw the attack.
void check_going_back(Expect& expect) {
    Field field;
    field.start_attack(0.0F);
    std::vector<sim::Snapshot> saved;
    while (field.find_projectile() && saved.size() < std::size_t{5} * kSecond) {
        saved.push_back(field.get_simulation().save());
        field.step(1);
    }
    const std::uint64_t hash = field.get_simulation().hash();
    const std::uint64_t end = field.get_simulation().get_tick();
    bool same = saved.size() > 60;
    for (std::size_t at = 0; at < saved.size(); at += 10) {
        Field fresh;
        for (Field* each : {&field, &fresh}) {
            same = each->get_simulation().restore(saved[at]) && same;
            each->step(static_cast<int>(end - saved[at].tick));
            same = same && each->get_simulation().hash() == hash;
        }
    }
    expect(same, "a projectile flies differently after going back to an earlier tick");
}

} // namespace

bool check_ranged_attack() {
    Expect expect;
    check_flight(expect);
    check_hits(expect);
    check_width(expect);
    check_pace(expect);
    check_going_back(expect);
    return expect.is_good();
}

} // namespace simcheck
