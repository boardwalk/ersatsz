// Measures how the generated dungeons play: the ways through them, and how much
// they differ for players who want different things. docs/measuring-dungeons.md
// explains the measures.

#include "abilities.h"
#include "dungeon/first.h"
#include "dungeon/generator.h"
#include "map.h"
#include "physics/runtime.h"
#include "players.h"
#include "sim/sim.h"
#include "walk.h"
#include "work/work.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <functional>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Options {
    std::string kind; // every kind if empty
    std::uint64_t seeds = 100;
    std::optional<std::uint64_t> seed;
    bool walks = false;
};

const char* const kUsage = "usage: ersatsz-measure [options]\n"
                           "  --kind NAME   only this kind of dungeon\n"
                           "  --seeds N     measure seeds 1 to N (100)\n"
                           "  --seed N      describe one dungeon instead\n"
                           "  --walk        also follow every route in the real simulation\n";

std::optional<Options> parse_options(const std::vector<std::string_view>& arguments) {
    Options options;
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::string_view name = arguments.at(index);
        if (name == "--walk") {
            options.walks = true;
            continue;
        }
        index += 1;
        if (index == arguments.size()) {
            return std::nullopt;
        }
        const std::string value(arguments.at(index));
        if (name == "--kind" && dungeon::has_kind(value)) {
            options.kind = value;
        } else if (name == "--seeds") {
            options.seeds = std::max(std::strtoull(value.c_str(), nullptr, 10), 1ULL);
        } else if (name == "--seed") {
            options.seed = std::strtoull(value.c_str(), nullptr, 10);
        } else {
            return std::nullopt;
        }
    }
    return options;
}

struct Measured {
    std::uint64_t seed = 0;
    dungeon::GeneratedDungeon made;
    measure::Map map;
    measure::Played played;
    // For each player, if asked for.
    std::vector<measure::Walked> walks;
};

Measured measure_dungeon(const std::string& kind, std::uint64_t seed,
                         const measure::Abilities& abilities, bool walks) {
    const world::Box envelope = dungeon::make_envelope(kind, dungeon::kFirstDungeonBase);
    Measured measured;
    measured.seed = seed;
    measured.made = dungeon::generate_dungeon(kind, seed, envelope);
    measured.map = measure::make_map(measured.made, envelope, abilities);
    measured.played = measure::play(measured.map);
    if (walks) {
        measured.walks.reserve(measured.played.players.size());
        for (const measure::Player& player : measured.played.players) {
            measured.walks.push_back(
                measure::walk_route(measured.made.level, measured.map, player.route));
        }
    }
    return measured;
}

void print_walks(const Measured& measured) {
    for (std::size_t player = 0; player < measured.walks.size(); ++player) {
        const measure::Walked& walked = measured.walks.at(player);
        if (!walked.arrived) {
            std::println("seed {}: the walk of the {} player ends at move {}, at {:.1f}, {:.1f}, "
                         "{:.1f} cells",
                         measured.seed, measured.played.players.at(player).name, walked.move,
                         walked.feet.x, walked.feet.y, walked.feet.z);
        }
    }
}

void print_summary(const std::string& kind, const std::vector<Measured>& dungeons) {
    std::println("\n{}, {} seeds\n{:<38}{:>14}{:>10}{:>14}{:>12}", kind, dungeons.size(), "",
                 "low (seed)", "typical", "high (seed)", "not zero");
    std::vector<std::vector<measure::Measure>> all;
    all.reserve(dungeons.size());
    for (const Measured& each : dungeons) {
        all.push_back(measure::make_measures(each.map, each.played));
    }
    for (std::size_t index = 0; index < all.front().size(); ++index) {
        std::vector<std::pair<double, std::uint64_t>> values;
        values.reserve(all.size());
        for (std::size_t number = 0; number < all.size(); ++number) {
            values.emplace_back(all.at(number).at(index).value, dungeons.at(number).seed);
        }
        std::ranges::sort(values);
        const measure::Measure& measure = all.front().at(index);
        const auto not_zero = static_cast<double>(std::ranges::count_if(
            values, [](const auto& each) { return std::abs(each.first) > 0.05; }));
        const auto show = [](const std::pair<double, std::uint64_t>& value) {
            return std::format("{:.1f} ({})", value.first, value.second);
        };
        std::println("  {:<34}{:>2}{:>14}{:>10.1f}{:>14}{:>11.0f}%", measure.name, measure.unit,
                     show(values.front()), values.at(values.size() / 2).first, show(values.back()),
                     100.0 * not_zero / static_cast<double>(values.size()));
    }
}

// Plays the dungeons in rows of ten, and prints how many rooms still look new in the
// first of a row, in the second, and so on.
void print_new_rooms(const std::vector<Measured>& dungeons) {
    constexpr std::size_t kInRow = 10;
    using Counts = std::array<double, kInRow>;
    std::vector<work::Task<Counts>> tasks;
    for (std::size_t first = 0; first + kInRow <= dungeons.size(); first += kInRow) {
        tasks.push_back(work::start_task([&dungeons, first] {
            Counts shares{};
            measure::Memory memory;
            for (std::size_t place = 0; place < kInRow; ++place) {
                const std::vector<measure::SeenRoom>& rooms =
                    dungeons.at(first + place).played.rooms;
                const auto count = std::ranges::count_if(rooms, [&](const measure::SeenRoom& each) {
                    return memory.add(each.look) >= measure::kAlike;
                });
                shares.at(place) = static_cast<double>(count) / static_cast<double>(rooms.size());
            }
            return shares;
        }));
    }
    if (tasks.empty()) {
        return;
    }
    Counts total{};
    for (work::Task<Counts>& task : tasks) {
        std::ranges::transform(total, task.take(), total.begin(), std::plus<>());
    }
    std::print("  rooms that look new, over ten dungeons in a row:");
    for (const double share : total) {
        std::print(" {:.0f}%", 100.0 * share / static_cast<double>(tasks.size()));
    }
    std::println("");
}

std::string describe_spaces(const Measured& measured, const measure::Route& route) {
    std::string text;
    for (const std::int32_t space : measure::find_spaces(measured.map, route)) {
        const auto index = static_cast<std::size_t>(space);
        if (index < measured.map.room_count) {
            text += std::format("{}{} {}", text.empty() ? "" : ", ",
                                measured.made.room_names.at(index), index + 1);
        }
    }
    return text;
}

void print_route(std::string_view name, const measure::Traits& traits) {
    std::print("{:<10}{:>8.1f} s{:>9}{:>8}{:>10.2f} s{:>10.1f} s", name, traits.seconds,
               traits.baddies, traits.chests,
               traits.hardest_jump / static_cast<float>(sim::kTicksPerSecond), traits.worst_miss);
}

void print_dungeon(const std::string& kind, const Measured& measured) {
    std::println("{} {}: {} rooms, {} baddies, {} chests, {} doors", kind, measured.seed,
                 measured.map.room_count, measured.map.baddie_count, measured.map.chest_count,
                 measured.map.door_count);
    std::println("\n{:<10}{:>10}{:>9}{:>8}{:>12}{:>12}{:>8}", "player", "time", "baddies", "chests",
                 "jump time", "worst miss", "apart");
    for (const measure::Player& player : measured.played.players) {
        print_route(player.name, player.traits);
        std::println("{:>7.0f}%  {}", 100.0 * player.apart,
                     describe_spaces(measured, player.route));
    }
    std::println("\nother ways out");
    for (const measure::OtherWay& way : measured.played.other_ways) {
        print_route(way.is_real ? "worth it" : "no better", way.traits);
        std::println("{:>10}{}", "", describe_spaces(measured, way.route));
    }
    std::println(
        "\nrooms in the order of the fighter, and how much each differs from those before");
    for (const measure::SeenRoom& each : measured.played.rooms) {
        std::println("  {:<12}{:>6.2f}{}",
                     std::format("{} {}", measured.made.room_names.at(each.room), each.room + 1),
                     each.difference,
                     each.difference < measure::kAlike ? "  looks like one before" : "");
    }
    print_summary(kind, {measured});
}

void measure_kind(const std::string& kind, const Options& options,
                  const measure::Abilities& abilities) {
    if (options.seed) {
        const Measured measured = measure_dungeon(kind, *options.seed, abilities, options.walks);
        if (measured.played.players.empty()) {
            std::println("{} {} cannot be finished", kind, measured.seed);
            return;
        }
        print_dungeon(kind, measured);
        print_walks(measured);
        return;
    }
    std::vector<work::Task<Measured>> tasks;
    for (std::uint64_t seed = 1; seed <= options.seeds; ++seed) {
        tasks.push_back(work::start_task([&kind, &abilities, seed, walks = options.walks] {
            return measure_dungeon(kind, seed, abilities, walks);
        }));
    }
    std::vector<Measured> dungeons;
    std::string impossible;
    for (work::Task<Measured>& task : tasks) {
        Measured measured = task.take();
        if (!measured.played.players.empty()) {
            dungeons.push_back(std::move(measured));
        } else {
            impossible += std::format(" {}", measured.seed);
        }
    }
    if (!dungeons.empty()) {
        print_summary(kind, dungeons);
        print_new_rooms(dungeons);
    }
    if (!impossible.empty()) {
        std::println("{}: these seeds cannot be finished:{}", kind, impossible);
    }
    for (const Measured& each : dungeons) {
        print_walks(each);
    }
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::optional<Options> options = parse_options({argv + 1, argv + argc});
        if (!options) {
            std::print(stderr, "{}", kUsage);
            return 2;
        }
        const physics::Runtime physics;
        const measure::Abilities abilities = measure::measure_abilities();
        const std::vector<std::string> kinds = options->kind.empty()
                                                   ? dungeon::get_kind_names()
                                                   : std::vector<std::string>{options->kind};
        for (const std::string& kind : kinds) {
            measure_kind(kind, *options, abilities);
        }
    } catch (const std::exception& error) {
        // std::println could throw.
        std::fputs("ersatsz-measure: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
    return 0;
}
