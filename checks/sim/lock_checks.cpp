#include "lock_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "sim/sim.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho = 1;
constexpr double kSite = 1.0;
constexpr std::uint64_t kSecond = sim::kTicksPerSecond;
constexpr std::uint64_t kMinute = 60 * kSecond;

// Metres to the east of the start. The door is a metre thick, and its far side
// is to the east.
constexpr float kKey = -5.0F;
constexpr float kDoor = 5.0F;
constexpr float kBefore = 4.0F;
constexpr float kInside = 5.5F;
constexpr float kBehind = 7.0F;
constexpr float kAway = 0.0F;

// A character on level ground with one lock.
class Hall {
public:
    explicit Hall(bool is_barred = false) : simulation_(make_floor(), {}, {}, game::load_kinds()) {
        simulation_.add_character(kWho, start_);
        sim::Values values = {
            {"door_size", world::Vec3(1.0F, 3.0F, 1.0F)},
            {"into", world::Vec3(1.0F, 0.0F, 0.0F)},
            {"site", kSite},
        };
        if (!is_barred) {
            sim::set_value(values, "key_offset", world::Vec3(kKey - kDoor, 0.0F, 0.0F));
            sim::set_value(values, "lock", 0.0);
        }
        const game::PartitionMessage message =
            game::make_object_message("lock", get_place(kDoor), std::move(values));
        simulation_.send_to_partition(message.at, message.name, message.values);
        step(4);
    }

    void step(int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            simulation_.step({});
        }
    }
    // Lets world time pass, as while the world is closed.
    void wait(std::uint64_t ticks) {
        simulation_.set_tick(simulation_.get_tick() + ticks);
        step(4);
    }
    void move_to(float east) {
        sim::CharacterObjects objects = simulation_.remove_character(kWho);
        objects.character.position = get_place(east);
        simulation_.add_character(std::move(objects));
        step(2);
    }
    // Uses whatever is at a place, facing it.
    void use_from(float east, float way) {
        move_to(east);
        simulation_.step({{kWho, sim::make_push_input(way, 0.0F)}});
        step(2);
        simulation_.step({{kWho, sim::make_input({sim::kUseControl})}});
        step(4);
    }
    void take_key() {
        use_from(kKey, 1.0F);
    }
    // Adds an object whose maker is gone, and was a distance away from here.
    void add_orphan(std::string kind, float maker_east) {
        const game::PartitionMessage message = game::make_object_message(
            std::move(kind), get_place(kAway),
            {
                {"lock", 0.0},
                {"made_at", get_place(maker_east)},
                {"made_by", sim::ObjectRef{.id = sim::IdAllocator::kFirstId + 1'000'000}},
                {"walks", true},
            });
        simulation_.send_to_partition(message.at, message.name, message.values);
        step(4);
    }
    void remove_site() {
        simulation_.send_to_partition(start_, "remove_site_objects", {{"site", kSite}});
        step(4);
    }

    [[nodiscard]] std::size_t count_lying(std::string_view kind) const {
        const std::vector<sim::ObjectInfo> objects = simulation_.get_objects();
        return static_cast<std::size_t>(
            std::ranges::count_if(objects, [&](const sim::ObjectInfo& each) {
                return each.kind == kind && each.owner == 0;
            }));
    }
    [[nodiscard]] std::size_t count_held() const {
        return simulation_.get_held_objects(kWho).size();
    }
    // Counts what lies there, and what the character holds.
    [[nodiscard]] bool has_objects(std::size_t doors, std::size_t keys, std::size_t held) const {
        return count_lying("door") == doors && count_lying("key") == keys && count_held() == held;
    }

private:
    [[nodiscard]] world::Position get_place(float east) const {
        return world::normalize(world::add_offset(start_, {east, 0.0F, 0.0F}));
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

void check_key(Expect& expect) {
    Hall hall;
    expect(hall.has_objects(1, 1, 0), "a lock does not make one door and one key");
    hall.wait(20 * kMinute);
    expect(hall.has_objects(1, 1, 0), "a lock replaces a door or a key that nobody touched");
    hall.use_from(kBefore, 1.0F);
    expect(hall.has_objects(1, 1, 0), "a door opens from the front without a key");
    hall.take_key();
    expect(hall.has_objects(1, 0, 1), "a character did not take the key of a lock");
    hall.wait(55 * kSecond);
    expect(hall.has_objects(1, 0, 1), "a key comes back too soon");
    hall.wait(6 * kSecond);
    expect(hall.has_objects(1, 1, 1), "a key does not come back a minute after it was taken");
    hall.take_key();
    expect(hall.has_objects(1, 0, 2), "a character cannot take a second key for the same door");
    hall.use_from(kBefore, 1.0F);
    expect(hall.has_objects(0, 0, 1),
           "a door does not open with one of its keys, and use up only that");
    hall.move_to(kAway);
    hall.wait(9 * kMinute);
    expect(hall.has_objects(0, 0, 1), "a door or its key comes back too soon");
    hall.wait((60 * kSecond) + kSecond);
    expect(hall.has_objects(1, 1, 1),
           "a door and its key do not come back ten minutes after it opened");
    hall.use_from(kBefore, 1.0F);
    expect(hall.has_objects(1, 1, 1), "the key of an old door opens the one that replaced it");
    hall.remove_site();
    expect(hall.has_objects(0, 0, 1), "a door or key stays when its site is removed");
}

void check_far_side(Expect& expect) {
    Hall hall;
    hall.use_from(kBehind, -1.0F);
    expect(hall.has_objects(0, 1, 0), "a door does not open without a key from its far side");
    hall.move_to(kInside);
    hall.wait(11 * kMinute);
    expect(hall.has_objects(0, 1, 0), "a door comes back with someone in the doorway");
    hall.move_to(kAway);
    hall.step(4);
    expect(hall.has_objects(1, 1, 0), "a door does not come back once its doorway is clear");
    hall.take_key();
    hall.use_from(kBefore, 1.0F);
    expect(hall.has_objects(0, 0, 0),
           "a key that lay there when its door came back is not a new one");
    hall.wait(11 * kMinute);
    hall.take_key();
    hall.use_from(kBehind, -1.0F);
    expect(hall.has_objects(0, 0, 1), "a door that opens from its far side uses up a key");
}

void check_barred(Expect& expect) {
    Hall hall(true);
    expect(hall.has_objects(1, 0, 0), "a barred door has a key");
    hall.use_from(kBefore, 1.0F);
    expect(hall.has_objects(1, 0, 0), "a barred door opens from the front");
    hall.use_from(kBehind, -1.0F);
    expect(hall.has_objects(0, 0, 0), "a barred door does not open from its far side");
    hall.move_to(kAway);
    hall.wait(11 * kMinute);
    expect(hall.has_objects(1, 0, 0), "a barred door does not come back");
}

// A maker that was forgotten makes everything again, so what it made before must
// go. While it may only be asleep, that must stay.
void check_left_over(Expect& expect) {
    for (const char* kind : {"key", "baddie"}) {
        Hall hall;
        const std::size_t before = hall.count_lying(kind);
        hall.add_orphan(kind, 2000.0F);
        expect(hall.count_lying(kind) == before + 1,
               "an object goes when its maker may only be asleep");
        hall.add_orphan(kind, 20.0F);
        expect(hall.count_lying(kind) == before + 1, "an object stays without its maker");
    }
}

} // namespace

bool check_locks() {
    Expect expect;
    check_left_over(expect);
    check_key(expect);
    check_far_side(expect);
    check_barred(expect);
    return expect.is_good();
}

} // namespace simcheck
