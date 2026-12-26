#include "map.h"

#include "world/level.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace measure {

namespace {

// In cells, from the middle of a key or chest.
constexpr float kReach = 2.5F;

// These follow assets/kinds/baddie.luau. In cells.
constexpr float kSight = 24.0F;
constexpr float kEyes = 2.4F;
constexpr float kFromHome = 60.0F;
constexpr float kStrikeReach = 3.2F;
constexpr float kStrikeHeight = 2.4F;
constexpr float kMaxDrop = 10.0F;

// Nobody relies on a jump that has to be timed more exactly than this. In ticks.
constexpr float kLeastWindow = 6.0F;
// The same for a jump over a pit, where a mistake costs more.
constexpr float kLeastDeadlyWindow = 12.0F;

// A jump over an obstacle clears it by this much. In cells.
constexpr float kClearance = 0.5F;

struct Offset {
    std::int32_t x = 0;
    std::int32_t z = 0;

    constexpr Offset(std::int32_t x_, std::int32_t z_) : x(x_), z(z_) {}
};
constexpr std::array<Offset, 8> kBeside = {
    Offset(1, 0),  Offset(1, 1),   Offset(0, 1),  Offset(-1, 1),
    Offset(-1, 0), Offset(-1, -1), Offset(0, -1), Offset(1, -1),
};

float get_length(float x, float z) {
    return std::sqrt((x * x) + (z * z));
}

float get_length(Offset offset) {
    return get_length(static_cast<float>(offset.x), static_cast<float>(offset.z));
}

struct Door {
    world::Vec3 low; // in cells from the envelope, as all below
    world::Vec3 high;
    world::Vec3 into;
    Marks marks = 0; // that open it from the front
};

struct Pit {
    world::Vec3 low;
    world::Vec3 high;
};

template <typename T> const T* find_value(const world::LevelObject& object, std::string_view name) {
    const auto found =
        std::ranges::find(object.values, name, [](const auto& each) { return each.first; });
    return found != object.values.end() ? std::get_if<T>(&found->second) : nullptr;
}

class MapMaker {
public:
    MapMaker(const dungeon::GeneratedDungeon& made, const world::Box& envelope,
             const Abilities& abilities)
        : level_(made.level), envelope_(envelope), abilities_(abilities) {
        map_.base = envelope.low;
        map_.size = envelope.size;
        map_.solids = Solids(envelope);
        map_.room_count = made.room_names.size();
        map_.space_count = level_.spaces.size() - level_.open_space_count;
    }

    Map make() {
        map_.solids.add_pieces(level_);
        read_objects();
        add_spots();
        describe_spots();
        moves_.resize(map_.spots.size());
        for (SpotIndex spot = 0; spot < map_.spots.size(); ++spot) {
            add_steps(spot);
        }
        for (SpotIndex spot = 0; spot < map_.spots.size(); ++spot) {
            add_falls(spot);
        }
        for (std::size_t baddie = 0; baddie < baddies_.size(); ++baddie) {
            add_danger(baddie);
        }
        add_jumps();
        map_.first_move.push_back(0);
        for (const std::vector<Move>& from : moves_) {
            map_.moves.insert(map_.moves.end(), from.begin(), from.end());
            map_.first_move.push_back(map_.moves.size());
        }
        return std::move(map_);
    }

private:
    // Ramps have heights between whole cells.
    [[nodiscard]] float get_step_up() const {
        return static_cast<float>(abilities_.step_up) + 0.1F;
    }

    [[nodiscard]] world::Vec3 get_place(const world::Position& position) const {
        return world::get_offset(world::make_position(envelope_.low), position) *
               static_cast<float>(world::kCellsPerMetre);
    }

    void read_lock(const world::LevelObject& object) {
        const auto* size = find_value<world::Vec3>(object, "door_size");
        const auto* into = find_value<world::Vec3>(object, "into");
        if (size == nullptr || into == nullptr) {
            throw std::invalid_argument("a lock has no door");
        }
        const world::Vec3 low = get_place(object.position);
        Door door = {.low = low, .high = low + (*size * 2.0F), .into = *into};
        // Barred doors get theirs later.
        const auto* first = find_value<double>(object, "lock");
        const auto* count = find_value<double>(object, "lock_count");
        if (first != nullptr && count != nullptr) {
            const Marks keys = (1U << static_cast<unsigned>(*count)) - 1U;
            door.marks = keys << static_cast<unsigned>(*first);
        }
        doors_.push_back(door);
    }

    void read_key_place(const world::LevelObject& object) {
        const auto* lock = find_value<double>(object, "lock");
        const auto* is_carried = find_value<bool>(object, "is_carried");
        if (lock == nullptr) {
            throw std::invalid_argument("a key place has no number");
        }
        const world::Vec3 place = get_place(object.position);
        map_.gifts.push_back({
            .place = place,
            .mark = Marks{1} << static_cast<unsigned>(*lock),
            .is_carried = is_carried != nullptr && *is_carried,
        });
        if (map_.gifts.back().is_carried) {
            baddies_.push_back(place);
        }
    }

    // Gives a mark to each barred door, after those of the keys.
    void count_door_marks() {
        map_.door_mark_count = map_.gifts.size();
        for (Door& door : doors_) {
            if (door.marks == 0) {
                door.marks = Marks{1} << map_.door_mark_count;
                map_.door_mark_count += 1;
            }
        }
    }

    void read_objects() {
        for (const world::LevelObject& object : level_.objects) {
            const world::Vec3 place = get_place(object.position);
            if (object.kind == "lock") {
                read_lock(object);
            } else if (object.kind == "key_place") {
                read_key_place(object);
            } else if (object.kind == "spawner") {
                baddies_.push_back(place);
            } else if (object.kind == "pit") {
                const auto* size = find_value<world::Vec3>(object, "size");
                if (size == nullptr) {
                    throw std::invalid_argument("a pit has no size");
                }
                pits_.push_back({
                    .low = place - world::Vec3(size->x, 0.0F, size->z),
                    .high = place + world::Vec3(size->x, size->y * 2.0F, size->z),
                });
            } else if (object.kind == "portal") {
                exit_ = place;
                const auto* facing = find_value<world::Vec3>(object, "facing");
                map_.exit_facing = facing != nullptr ? *facing : world::Vec3();
            }
            const auto* box = find_value<world::Vec3>(object, "box");
            if (box != nullptr) {
                map_.solids.add_box(place, *box * 2.0F);
            }
            if (box != nullptr && object.kind == "chest") {
                chests_.push_back(place + world::Vec3(box->x, 0.0F, box->z));
            }
        }
        count_door_marks();
        if (map_.door_mark_count + chests_.size() >= std::numeric_limits<Marks>::digits ||
            baddies_.size() > std::numeric_limits<Baddies>::digits) {
            throw std::runtime_error(
                "the dungeon has more doors, chests or baddies than can be counted");
        }
        for (const auto [number, chest] : std::views::enumerate(chests_)) {
            map_.gifts.push_back({
                .place = chest,
                .mark = Marks{1} << (map_.door_mark_count + static_cast<std::size_t>(number)),
            });
        }
        map_.door_count = doors_.size();
        for (const Door& door : doors_) {
            map_.door_marks.push_back(door.marks);
        }
        map_.chest_count = chests_.size();
        map_.baddie_count = baddies_.size();
    }

    // Nobody can stand there, so no way leads through it.
    [[nodiscard]] bool is_in_pit(std::int32_t x, std::int32_t z, float height) const {
        const world::Vec3 at(static_cast<float>(x), height, static_cast<float>(z));
        return std::ranges::any_of(pits_, [&](const Pit& pit) {
            return at.x >= pit.low.x && at.x <= pit.high.x && at.y >= pit.low.y &&
                   at.y <= pit.high.y && at.z >= pit.low.z && at.z <= pit.high.z;
        });
    }

    void add_spots() {
        map_.first_spot.push_back(0);
        for (std::int32_t z = 0; z <= envelope_.size.z; ++z) {
            for (std::int32_t x = 0; x <= envelope_.size.x; ++x) {
                for (const float height : map_.solids.find_floors(x, z)) {
                    if (!is_in_pit(x, z, height)) {
                        map_.spots.push_back({.x = x, .z = z, .height = height});
                    }
                }
                map_.first_spot.push_back(static_cast<SpotIndex>(map_.spots.size()));
            }
        }
    }

    [[nodiscard]] std::optional<SpotIndex> find_spot(std::int32_t x, std::int32_t z, float height,
                                                     float slack) const {
        for (const SpotIndex spot : map_.get_spots_at(x, z)) {
            if (std::abs(map_.spots.at(spot).height - height) <= slack) {
                return spot;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::int32_t find_door(float x, float z, float height) const {
        const auto found = std::ranges::find_if(doors_, [&](const Door& door) {
            return x > door.low.x - 1.0F && x < door.high.x + 1.0F && z > door.low.z - 1.0F &&
                   z < door.high.z + 1.0F && height + kBodyHeight > door.low.y &&
                   height < door.high.y;
        });
        return found != doors_.end() ? static_cast<std::int32_t>(found - doors_.begin()) : -1;
    }

    [[nodiscard]] std::int32_t find_space(const world::Position& middle) const {
        for (std::size_t space = 0; space < map_.space_count; ++space) {
            if (world::is_inside(level_.spaces.at(space), middle)) {
                return static_cast<std::int32_t>(space);
            }
        }
        return -1;
    }

    void describe_spots() {
        const world::Vec3 entrance = get_place(dungeon::get_entrance(envelope_));
        float nearest = std::numeric_limits<float>::max();
        for (SpotIndex index = 0; index < map_.spots.size(); ++index) {
            Spot& spot = map_.spots.at(index);
            const auto x = static_cast<float>(spot.x);
            const auto z = static_cast<float>(spot.z);
            spot.space =
                find_space(world::add_offset(map_.get_position(index), {0.0F, 0.25F, 0.0F}));
            spot.door = find_door(x, z, spot.height);
            for (const Gift& gift : map_.gifts) {
                if (get_length(gift.place.x - x, gift.place.z - z) <= kReach &&
                    std::abs(gift.place.y - spot.height) < 2.0F) {
                    spot.gives |= gift.mark;
                }
            }
            spot.is_exit = get_length(exit_.x - x, exit_.z - z) < 0.6F &&
                           std::abs(exit_.y - spot.height) < 1.0F;
            const float from_entrance =
                get_length(entrance.x - x, entrance.z - z) + std::abs(entrance.y - spot.height);
            if (from_entrance < nearest) {
                nearest = from_entrance;
                map_.start = index;
            }
        }
    }

    // A door is opened with its key, or from behind without one.
    void add_move(SpotIndex from, Move move) {
        const Spot& a = map_.spots.at(from);
        const Spot& b = map_.spots.at(move.to);
        if (b.door >= 0 && b.door != a.door) {
            const Door& door = doors_.at(static_cast<std::size_t>(b.door));
            const world::Vec3 middle = (door.low + door.high) * 0.5F;
            const float behind = ((static_cast<float>(a.x) - middle.x) * door.into.x) +
                                 ((static_cast<float>(a.z) - middle.z) * door.into.z);
            (behind > 0.0F ? move.gives : move.needs) = door.marks;
        }
        moves_.at(from).push_back(move);
    }

    [[nodiscard]] std::optional<SpotIndex> find_step(const Spot& from, Offset by) const {
        return find_spot(from.x + by.x, from.z + by.z, from.height, get_step_up());
    }

    // Goes to the eight corners around it, and to the eight just past them, so that
    // walks in most directions are straight.
    void add_steps(SpotIndex from) {
        const Spot& spot = map_.spots.at(from);
        const auto add = [&](SpotIndex to, Offset by) {
            const float seconds = get_length(by) * world::kCellSize / abilities_.run_speed;
            add_move(from, {.to = to, .seconds = seconds});
        };
        std::array<std::optional<SpotIndex>, 8> steps;
        for (std::size_t way = 0; way < kBeside.size(); ++way) {
            const std::optional<SpotIndex> to = find_step(spot, kBeside.at(way));
            steps.at(way) = to;
            if (to) {
                add(*to, kBeside.at(way));
            }
        }
        for (std::size_t way = 0; way < kBeside.size(); ++way) {
            const std::size_t next = (way + 1) % kBeside.size();
            const std::optional<SpotIndex> left = steps.at(way);
            const std::optional<SpotIndex> right = steps.at(next);
            if (!left || !right) {
                continue;
            }
            const Offset rest = kBeside.at(next);
            const Offset by(kBeside.at(way).x + rest.x, kBeside.at(way).z + rest.z);
            const std::optional<SpotIndex> to = find_step(map_.spots.at(*left), rest);
            const std::int32_t door = map_.spots.at(*left).door;
            if (to && door == map_.spots.at(*right).door &&
                (door == spot.door || door == map_.spots.at(*to).door)) {
                add(*to, by);
            }
        }
    }

    void add_falls(SpotIndex from) {
        const Spot& spot = map_.spots.at(from);
        for (const Offset by : kBeside) {
            const std::int32_t x = spot.x + by.x;
            const std::int32_t z = spot.z + by.z;
            if (find_step(spot, by) || !map_.solids.is_free(x, z, spot.height)) {
                continue;
            }
            const float top = map_.solids.find_top_below(x, z, spot.height);
            const std::optional<SpotIndex> to = find_spot(x, z, top, 0.1F);
            if (to) {
                const float walk = get_length(by) * world::kCellSize / abilities_.run_speed;
                add_move(from, {
                                   .to = *to,
                                   .seconds = std::max(
                                       walk, abilities_.get_fall_seconds(spot.height - top)),
                                   .is_fall = true,
                               });
            }
        }
    }

    [[nodiscard]] bool is_edge(const Spot& spot) const {
        return std::ranges::any_of(kBeside, [&](Offset by) { return !find_step(spot, by); });
    }

    // Returns the one of the eight directions that is nearest.
    static Offset find_direction(Offset by) {
        const float length = get_length(by);
        return {static_cast<std::int32_t>(std::lround(static_cast<float>(by.x) / length)),
                static_cast<std::int32_t>(std::lround(static_cast<float>(by.z) / length))};
    }

    // Checks the air on the way of a jump. A low ceiling may cut the jump short.
    [[nodiscard]] bool is_way_clear(const Spot& from, const Spot& to, Offset by) const {
        const float length = get_length(by);
        const auto steps = static_cast<std::int32_t>(std::ceil(length));
        const float least = std::max(from.height, to.height) + kClearance;
        for (std::int32_t step = 1; step < steps; ++step) {
            const float share = static_cast<float>(step) / static_cast<float>(steps);
            const std::int32_t x =
                from.x + static_cast<std::int32_t>(std::lround(static_cast<float>(by.x) * share));
            const std::int32_t z =
                from.z + static_cast<std::int32_t>(std::lround(static_cast<float>(by.z) * share));
            if ((x == to.x && z == to.z) || (x == from.x && z == from.z)) {
                continue;
            }
            const float along = length * share * world::kCellSize;
            const float height =
                from.height + (abilities_.get_arc_height(along) / world::kCellSize);
            if (find_door(static_cast<float>(x), static_cast<float>(z), from.height) >= 0 ||
                (!map_.solids.is_free(x, z, height) && !map_.solids.is_free(x, z, least))) {
                return false;
            }
        }
        // Nothing may be in the way of the fall at the end.
        const float arc =
            from.height + (abilities_.get_arc_height(length * world::kCellSize) / world::kCellSize);
        const float falls_from =
            map_.solids.is_free(to.x, to.z, arc) ? std::max(arc, least) : least;
        return map_.solids.is_free(to.x, to.z, falls_from) &&
               map_.solids.find_top_below(to.x, to.z, falls_from) <= to.height + 0.1F;
    }

    // Only jumps from edge to edge count, because the others are as good as walking.
    [[nodiscard]] std::optional<Move> find_jump(const Spot& from, SpotIndex target) const {
        const Spot& to = map_.spots.at(target);
        const Offset by(to.x - from.x, to.z - from.z);
        const float rise = to.height - from.height;
        const Offset ahead = find_direction(by);
        const Offset back(-ahead.x, -ahead.z);
        if (find_step(from, ahead) || find_step(to, back) ||
            (rise < 0.0F && !map_.solids.is_free(to.x + back.x, to.z + back.z, to.height))) {
            return std::nullopt;
        }
        // Next to a wall, the ground goes on for as far as the wall.
        const bool is_at_wall =
            !map_.solids.is_free(from.x + ahead.x, from.z + ahead.z, from.height);
        const float distance = get_length(by) * world::kCellSize;
        const float gap = is_at_wall
                              ? std::max(distance - (get_length(ahead) * world::kCellSize), 0.0F)
                              : distance;
        const float window = abilities_.get_window(gap, rise);
        if (window < kLeastWindow || !is_way_clear(from, to, by)) {
            return std::nullopt;
        }
        const bool is_deadly = is_over_pit(from, by);
        if (is_deadly && window < kLeastDeadlyWindow) {
            return std::nullopt;
        }
        const float seconds = abilities_.get_jump_seconds(distance, rise);
        return Move{
            .to = target,
            .seconds = seconds,
            .window = window,
            .is_deadly = is_deadly,
        };
    }

    [[nodiscard]] bool is_over_pit(const Spot& from, Offset by) const {
        const std::int32_t length = std::max(std::abs(by.x), std::abs(by.z));
        return !pits_.empty() &&
               std::ranges::any_of(std::views::iota(1, length), [&](std::int32_t part) {
                   const std::int32_t x = from.x + (by.x * part / length);
                   const std::int32_t z = from.z + (by.z * part / length);
                   return is_in_pit(x, z, map_.solids.find_top_below(x, z, from.height));
               });
    }

    void add_jumps() {
        std::vector<char> edges;
        edges.reserve(map_.spots.size());
        for (const Spot& spot : map_.spots) {
            edges.push_back(is_edge(spot) && spot.door < 0 ? 1 : 0);
        }
        const auto far = static_cast<std::int32_t>(
            std::ceil(abilities_.get_widest_gap(static_cast<float>(kLowestLanding)) /
                      world::kCellSize) +
            1.0F);
        for (SpotIndex from = 0; from < map_.spots.size(); ++from) {
            if (edges.at(from) == 0) {
                continue;
            }
            const Spot& spot = map_.spots.at(from);
            for (std::int32_t z = spot.z - far; z <= spot.z + far; ++z) {
                for (std::int32_t x = spot.x - far; x <= spot.x + far; ++x) {
                    add_jumps_to(from, x, z, edges);
                }
            }
        }
    }

    void add_jumps_to(SpotIndex from, std::int32_t x, std::int32_t z,
                      const std::vector<char>& edges) {
        const Spot& spot = map_.spots.at(from);
        if (x == spot.x && z == spot.z) {
            return;
        }
        for (const SpotIndex to : map_.get_spots_at(x, z)) {
            if (edges.at(to) == 0 ||
                map_.spots.at(to).height < spot.height + static_cast<float>(kLowestLanding)) {
                continue;
            }
            if (const std::optional<Move> jump = find_jump(spot, to)) {
                add_move(from, *jump);
            }
        }
    }

    // Finds every spot that a baddie can walk to, or fall to. They do not jump, or walk
    // off a deep drop.
    [[nodiscard]] std::vector<SpotIndex> find_walked_by(const world::Vec3& home) const {
        const std::optional<SpotIndex> first =
            find_spot(static_cast<std::int32_t>(home.x), static_cast<std::int32_t>(home.z), home.y,
                      get_step_up());
        if (!first) {
            throw std::runtime_error("a baddie has no place to stand");
        }
        std::vector<char> seen(map_.spots.size(), 0);
        std::vector<SpotIndex> found = {*first};
        seen.at(*first) = 1;
        for (std::size_t next = 0; next < found.size(); ++next) {
            for (const Move& move : moves_.at(found.at(next))) {
                const Spot& to = map_.spots.at(move.to);
                const float away = get_length(static_cast<float>(to.x) - home.x,
                                              static_cast<float>(to.z) - home.z);
                const float drop = map_.spots.at(found.at(next)).height - to.height;
                if (seen.at(move.to) == 0 && to.door < 0 && away <= kFromHome && drop <= kMaxDrop) {
                    seen.at(move.to) = 1;
                    found.push_back(move.to);
                }
            }
        }
        return found;
    }

    // Doors count as closed.
    [[nodiscard]] bool is_door_between(const world::Vec3& from, const world::Vec3& to) const {
        constexpr std::int32_t kSteps = 48;
        return std::ranges::any_of(doors_, [&](const Door& door) {
            return std::ranges::any_of(std::views::iota(0, kSteps), [&](std::int32_t step) {
                const world::Vec3 at = from + ((to - from) * (static_cast<float>(step) / kSteps));
                return at.x > door.low.x && at.x < door.high.x && at.y > door.low.y &&
                       at.y < door.high.y && at.z > door.low.z && at.z < door.high.z;
            });
        });
    }

    // Marks the spots that a baddie can walk up to, close enough to strike.
    [[nodiscard]] std::vector<char> find_struck_by(const world::Vec3& home) const {
        std::vector<Offset> around;
        const auto reach = static_cast<std::int32_t>(kStrikeReach);
        for (std::int32_t z = -reach; z <= reach; ++z) {
            for (std::int32_t x = -reach; x <= reach; ++x) {
                if (get_length(Offset(x, z)) <= kStrikeReach) {
                    around.emplace_back(x, z);
                }
            }
        }
        std::vector<char> struck(map_.spots.size(), 0);
        for (const SpotIndex walked : find_walked_by(home)) {
            const Spot& spot = map_.spots.at(walked);
            for (const Offset by : around) {
                for (const SpotIndex near : map_.get_spots_at(spot.x + by.x, spot.z + by.z)) {
                    const float up = std::abs(map_.spots.at(near).height - spot.height);
                    struck.at(near) = up <= kStrikeHeight ? 1 : struck.at(near);
                }
            }
        }
        return struck;
    }

    // A character is in danger where the baddie sees it and can come close enough.
    void add_danger(std::size_t baddie) {
        const world::Vec3 home = baddies_.at(baddie);
        const std::vector<char> struck = find_struck_by(home);
        const world::Vec3 eyes = home + world::Vec3(0.0F, kEyes, 0.0F);
        for (SpotIndex index = 0; index < map_.spots.size(); ++index) {
            Spot& spot = map_.spots.at(index);
            const world::Vec3 body(static_cast<float>(spot.x), spot.height + kEyes,
                                   static_cast<float>(spot.z));
            const world::Vec3 way = body - eyes;
            const bool is_near =
                (way.x * way.x) + (way.y * way.y) + (way.z * way.z) <= kSight * kSight;
            if (is_near && map_.solids.can_see(eyes, body) && !is_door_between(eyes, body)) {
                (struck.at(index) != 0 ? spot.danger : spot.above) |= Baddies{1} << baddie;
            }
        }
    }

    const world::Level& level_;
    world::Box envelope_;
    const Abilities& abilities_;
    Map map_;
    std::vector<std::vector<Move>> moves_;
    std::vector<Door> doors_;
    std::vector<Pit> pits_;
    std::vector<world::Vec3> chests_;
    std::vector<world::Vec3> baddies_;
    world::Vec3 exit_;
};

} // namespace

world::Position Map::get_position(SpotIndex spot) const {
    const Spot& at = spots.at(spot);
    return world::add_offset(world::make_position(base + world::Cell(at.x, 0, at.z)),
                             {0.0F, at.height * world::kCellSize, 0.0F});
}

std::ranges::iota_view<SpotIndex, SpotIndex> Map::get_spots_at(std::int32_t x,
                                                               std::int32_t z) const {
    if (x < 0 || z < 0 || x > size.x || z > size.z) {
        return std::views::iota(SpotIndex{0}, SpotIndex{0});
    }
    const std::size_t corner =
        (static_cast<std::size_t>(z) * static_cast<std::size_t>(size.x + 1)) +
        static_cast<std::size_t>(x);
    return std::views::iota(first_spot.at(corner), first_spot.at(corner + 1));
}

Map make_map(const dungeon::GeneratedDungeon& made, const world::Box& envelope,
             const Abilities& abilities) {
    return MapMaker(made, envelope, abilities).make();
}

} // namespace measure
