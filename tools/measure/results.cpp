#include "results.h"

#include "dungeon/first.h"
#include "looks.h"
#include "scripts.h"
#include "work/work.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace measure {

namespace {

constexpr std::size_t kInRow = 10;

// Plays the dungeons in rows of ten, and returns the average of the rows.
std::vector<double> count_new_rooms(const std::vector<Measured>& dungeons) {
    using Shares = std::array<double, kInRow>;
    std::vector<work::Task<Shares>> tasks;
    for (std::size_t first = 0; first + kInRow <= dungeons.size(); first += kInRow) {
        tasks.push_back(work::start_task([&dungeons, first] {
            Shares shares{};
            Memory memory;
            for (std::size_t place = 0; place < kInRow; ++place) {
                const std::vector<SeenRoom>& rooms = dungeons.at(first + place).played.rooms;
                const auto count = std::ranges::count_if(
                    rooms, [&](const SeenRoom& each) { return memory.add(each.look) >= kAlike; });
                shares.at(place) = static_cast<double>(count) / static_cast<double>(rooms.size());
            }
            return shares;
        }));
    }
    std::vector<double> total(tasks.empty() ? 0 : kInRow, 0.0);
    for (work::Task<Shares>& task : tasks) {
        std::ranges::transform(total, task.take(), total.begin(), std::plus<>());
    }
    for (double& share : total) {
        share /= static_cast<double>(tasks.size());
    }
    return total;
}

} // namespace

Measured measure_dungeon(const std::string& kind, std::uint64_t seed, const Abilities& abilities,
                         bool walks) {
    const world::Box envelope =
        dungeon::make_envelope(get_scripts(), kind, dungeon::kFirstDungeonBase);
    Measured measured;
    measured.seed = seed;
    measured.made = dungeon::generate_dungeon(get_scripts(), kind, seed, envelope);
    measured.map = make_map(measured.made, envelope, abilities);
    measured.played = play(measured.map);
    if (walks) {
        measured.walks.reserve(measured.played.players.size());
        for (const Player& player : measured.played.players) {
            measured.walks.push_back(walk_route(measured.made.level, measured.map, player.route));
        }
    }
    return measured;
}

Results measure_kind(const std::string& kind, std::uint64_t seeds, const Abilities& abilities,
                     bool walks) {
    std::vector<work::Task<Measured>> tasks;
    for (std::uint64_t seed = 1; seed <= seeds; ++seed) {
        tasks.push_back(work::start_task([&kind, &abilities, seed, walks] {
            return measure_dungeon(kind, seed, abilities, walks);
        }));
    }
    Results results;
    results.kind = kind;
    for (work::Task<Measured>& task : tasks) {
        Measured measured = task.take();
        if (measured.played.players.empty()) {
            results.impossible.push_back(measured.seed);
        } else {
            results.dungeons.push_back(std::move(measured));
        }
    }
    results.new_in_row = count_new_rooms(results.dungeons);
    return results;
}

} // namespace measure
