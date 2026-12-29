#pragma once

#include "script/compiled_scripts.h"
#include "script/scripts.h"
#include "world/level.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Makes the ground that an object brings with it, as the script of its kind says: what
// stands outside, and rooms cut out of the rock in a box (docs/dungeons.md).
namespace dungeon {

// The corner of a dungeon that is made by itself. It is near the corner of a sector, so that
// dungeons cross into others.
inline constexpr world::Cell kLoneDungeonBase(1992, 0, -824);

// A kind of object that brings ground. `plans` are the names that its script knows.
struct Kind {
    std::string name;
    std::vector<std::string> plans;
};

// The ground that a plan needs, in cells: its size east and south, how much the ground
// may rise, and how high it stands.
struct Claim {
    world::FlatCell size;
    std::int32_t max_unevenness = 0;
    std::int32_t height = 0;
};

// `origin` is the cell of the object, and `size` the ground that it claims from there.
struct Request {
    std::string_view kind;
    std::string_view plan;
    std::uint64_t seed = 0;
    world::Cell origin;
    world::FlatCell size;
};

// The land around a request, for the scripts. Positions are in cells east and south of
// the origin, and heights in cells above it.
class Ground {
public:
    Ground() = default;
    virtual ~Ground() = default;
    Ground(const Ground&) = delete;
    Ground& operator=(const Ground&) = delete;
    Ground(Ground&&) = delete;
    Ground& operator=(Ground&&) = delete;

    [[nodiscard]] virtual double get_height(std::int32_t east, std::int32_t south) const = 0;
    // The lowest and highest of the surface, over the whole blocks that the area touches.
    [[nodiscard]] virtual std::array<double, 2> measure(world::Cell low,
                                                        world::Cell high) const = 0;
    [[nodiscard]] virtual bool has_wall(world::Cell low, world::Cell high) const = 0;
    [[nodiscard]] virtual std::int32_t get_block_size() const = 0;
};

// The outside as the engine knows it, in cells of the world: the box for the rooms, the
// holes in the land's surface, the ground a walker goes round, and the end of a walk to it.
struct Outside {
    world::Box inside;
    std::vector<world::Area> holes;
    std::vector<world::Area> blocked;
    world::Position entrance;
    // For the object, from its script.
    decltype(world::LevelObject::values) values;

    bool operator==(const Outside&) const = default;
};

struct GeneratedDungeon {
    world::Level level;
    Outside outside;
    std::vector<std::string> room_names;
    // For tests: places to stand below and above each drop, and beside each door.
    std::vector<std::array<world::Position, 2>> drops;
    std::vector<std::array<world::Position, 2>> doors;
};

// A room design in a block of rock, for tests.
struct RoomSample {
    std::string name;
    world::Level level;
};

class Designer;

// Makes ground with one set of scripts. Every thread can use it.
class Generator {
public:
    explicit Generator(script::SharedScripts scripts);
    ~Generator();
    Generator(const Generator&) = delete;
    Generator& operator=(const Generator&) = delete;
    Generator(Generator&&) = delete;
    Generator& operator=(Generator&&) = delete;

    [[nodiscard]] const std::vector<Kind>& get_kinds() const {
        return kinds_;
    }

    [[nodiscard]] const Kind* find_kind_with(std::string_view plan) const;

    [[nodiscard]] std::optional<Claim> get_claim(std::string_view kind,
                                                 std::string_view plan) const;

    // Returns nothing if the ground or the plan is unsuitable. Without `whole`, makes only
    // the outside, which is quick. Throws if no attempt at the rooms works out.
    [[nodiscard]] std::optional<GeneratedDungeon> make(const Request& request, const Ground& ground,
                                                       bool whole) const;

    // Makes one by itself, with its corner at `low` and a level field around it. Throws
    // if it cannot be made.
    [[nodiscard]] GeneratedDungeon make_alone(std::string_view kind, std::string_view plan,
                                              std::uint64_t seed, world::Cell low) const;

    [[nodiscard]] std::vector<RoomSample> make_room_samples(world::Cell low) const;

private:
    [[nodiscard]] bool has_plan(std::string_view kind, std::string_view plan) const;

    // Calls `work` with a designer that no other thread is using.
    template <typename Work> auto use_designer(const Work& work) const;

    script::SharedCompiled scripts_;
    mutable std::mutex mutex_;
    mutable std::vector<std::unique_ptr<Designer>> idle_;
    // Declared last, because a designer reads them.
    std::vector<Kind> kinds_;
};

using SharedGenerator = std::shared_ptr<const Generator>;

// The contents of assets/types/dungeon.luau.
[[nodiscard]] std::string_view get_script_types();

} // namespace dungeon
