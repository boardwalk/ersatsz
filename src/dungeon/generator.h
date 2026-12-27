#pragma once

#include "script/scripts.h"
#include "world/level.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// Cuts a dungeon that the scripts in assets/dungeon design out of the rock in a box of
// the world, its envelope (docs/dungeons.md).
namespace dungeon {

constexpr std::int32_t kColumnCells = 40;
constexpr std::int32_t kFloorCells = 8;

// Each kind in assets/dungeon/kinds.luau has one. `shape` is the usual size of the
// envelope: columns east, floors, and columns south.
struct Kind {
    std::string name;
    world::Cell shape;
};

// An envelope of the usual size.
[[nodiscard]] world::Box make_envelope(const Kind& kind, world::Cell low);

struct GeneratedDungeon {
    world::Level level;
    // The number of the attempt that worked, from 0.
    std::uint32_t attempt = 0;
    std::vector<std::string> room_names;
    // For tests: places to stand below and above each drop, and beside each door.
    std::vector<std::array<world::Position, 2>> drops;
    std::vector<std::array<world::Position, 2>> doors;
};

constexpr std::int32_t kMaxEnvelopeFloors = 31;
constexpr std::int32_t kMaxEnvelopeColumns = 8;

constexpr std::int32_t kCuttingStep = 8;

// A way down to a dungeon under the land. Heights are in cells of the world.
struct Cutting {
    // A multiple of kCuttingStep, and at least twice the height of the ramp.
    std::int32_t length = 0;
    std::int32_t ramp_top = 0;
    // One for each kCuttingStep, from west to east.
    std::vector<std::int32_t> wall_tops;
    std::int32_t back_top = 0;
    world::Cell exit;         // on the ground
    world::Position approach; // for tests, so not compared

    bool operator==(const Cutting& other) const {
        return length == other.length && ramp_top == other.ramp_top &&
               wall_tops == other.wall_tops && back_top == other.back_top && exit == other.exit;
    }
};

[[nodiscard]] world::Box get_cutting_air(const world::Box& envelope, const Cutting& cutting);

// Makes only what a generator puts outside the envelope.
[[nodiscard]] world::Level make_exterior(const world::Box& envelope, const Cutting& cutting);

// The middle of the bottom edge of the entrance.
[[nodiscard]] world::Position get_entrance(const world::Box& envelope);

// A room design in a block of rock, with a circuit along all its paths, for tests.
struct RoomSample {
    std::string name;
    world::Level level;
};

class Designer;

// Makes dungeons with one set of scripts. Every thread can use it.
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

    // Null if there is no such kind.
    [[nodiscard]] const Kind* find_kind(std::string_view name) const;

    // Puts a field over the dungeon. Throws if there is no such kind, or the size is
    // unsuitable.
    [[nodiscard]] GeneratedDungeon generate(std::string_view kind, std::uint64_t seed,
                                            const world::Box& envelope) const;

    // Puts a cutting beside it instead. Also throws if that is too steep or too low.
    [[nodiscard]] GeneratedDungeon generate(std::string_view kind, std::uint64_t seed,
                                            const world::Box& envelope, const Cutting& cutting,
                                            std::uint32_t first_attempt = 0) const;

    [[nodiscard]] std::vector<RoomSample> make_room_samples(world::Cell low) const;

private:
    // Calls `work` with a designer that no other thread is using.
    template <typename Work> auto use_designer(const Work& work) const;

    [[nodiscard]] GeneratedDungeon generate_with(std::string_view kind, std::uint64_t seed,
                                                 const world::Box& envelope, const Cutting* cutting,
                                                 std::uint32_t first_attempt) const;

    script::SharedScripts scripts_;
    mutable std::mutex mutex_;
    mutable std::vector<std::unique_ptr<Designer>> idle_;
    // Declared last, because a designer reads them.
    std::vector<Kind> kinds_;
};

using SharedGenerator = std::shared_ptr<const Generator>;

// The contents of assets/types/dungeon.luau.
[[nodiscard]] std::string_view get_script_types();

} // namespace dungeon
