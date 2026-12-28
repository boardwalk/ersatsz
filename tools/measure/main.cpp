// Measures how the generated dungeons play: the ways through them, and how much
// they differ for players who want different things. docs/measuring-dungeons.md
// explains the measures.

#include "abilities.h"
#include "dungeon/generator.h"
#include "files/files.h"
#include "map.h"
#include "page.h"
#include "physics/runtime.h"
#include "players.h"
#include "results.h"
#include "scripts.h"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <print>
#include <stdexcept>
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
    // Files, or empty.
    std::string page;
    std::string before;
};

using measure::Measured;

const char* const kUsage = "usage: ersatsz-measure [options]\n"
                           "  --kind NAME   only this kind of dungeon\n"
                           "  --seeds N     measure seeds 1 to N (100)\n"
                           "  --seed N      describe one dungeon instead\n"
                           "  --walk        also follow every route in the real simulation\n"
                           "  --page FILE   write a web page with pictures (FILE.html)\n"
                           "  --before FILE compare with an older page in the new one\n";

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
        if (name == "--kind" && measure::get_dungeons().find_kind_with(value) != nullptr) {
            options.kind = value;
        } else if (name == "--seeds") {
            options.seeds = std::max(std::strtoull(value.c_str(), nullptr, 10), 1ULL);
        } else if (name == "--seed") {
            options.seed = std::strtoull(value.c_str(), nullptr, 10);
        } else if (name == "--page") {
            options.page = value;
        } else if (name == "--before") {
            options.before = value;
        } else {
            return std::nullopt;
        }
    }
    const bool is_page_wrong =
        options.page.empty() ? !options.before.empty() : options.seed.has_value();
    return is_page_wrong ? std::nullopt : std::optional(options);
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
               traits.hardest_jump / static_cast<float>(timing::TickRate::kDefault),
               traits.worst_miss);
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
    std::println("\ntasks to get out: {}\n\nother ways out", measured.played.tasks);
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

// Prints the different tasks, with the number of dungeons that have each.
void print_tasks(const std::vector<Measured>& dungeons) {
    std::map<std::string, std::size_t> counts;
    for (const Measured& each : dungeons) {
        counts[each.played.tasks] += 1;
    }
    std::println("  tasks to get out:");
    for (const auto& [tasks, count] : counts) {
        std::println("{:>8} {}", count, tasks);
    }
}

void print_results(const measure::Results& results) {
    if (!results.dungeons.empty()) {
        print_summary(results.kind, results.dungeons);
        print_tasks(results.dungeons);
    }
    if (!results.new_in_row.empty()) {
        std::print("  rooms that look new, over ten dungeons in a row:");
        for (const double share : results.new_in_row) {
            std::print(" {:.0f}%", 100.0 * share);
        }
        std::println("");
    }
    if (!results.impossible.empty()) {
        std::print("{}: these seeds cannot be finished:", results.kind);
        for (const std::uint64_t seed : results.impossible) {
            std::print(" {}", seed);
        }
        std::println("");
    }
    for (const Measured& each : results.dungeons) {
        print_walks(each);
    }
}

void describe_one(const measure::Plan& plan, std::uint64_t seed,
                  const measure::Abilities& abilities, bool walks) {
    const Measured measured = measure::measure_dungeon(plan, seed, abilities, walks);
    if (measured.played.players.empty()) {
        std::println("{} {} cannot be finished", plan.name, measured.seed);
        return;
    }
    print_dungeon(plan.name, measured);
    print_walks(measured);
}

// Returns nothing without a file.
std::string read_before(const std::string& file) {
    if (file.empty()) {
        return {};
    }
    const std::optional<std::string> page = files::read(file);
    std::optional<std::string> data = page ? measure::find_page_data(*page) : std::nullopt;
    if (!data) {
        throw std::runtime_error(file + " is not a page that this tool made");
    }
    return *std::move(data);
}

int run(const Options& options) {
    // First, because the rest takes a while.
    const std::string before = read_before(options.before);
    const physics::Runtime physics;
    const measure::Abilities abilities = measure::measure_abilities();
    std::vector<measure::Results> all;
    std::vector<measure::Plan> plans;
    for (const dungeon::Kind& kind : measure::get_dungeons().get_kinds()) {
        for (const std::string& name : kind.plans) {
            plans.push_back({.kind = kind.name, .name = name});
        }
    }
    for (const measure::Plan& plan : plans) {
        if (!options.kind.empty() && plan.name != options.kind) {
            continue;
        }
        if (options.seed) {
            describe_one(plan, *options.seed, abilities, options.walks);
            continue;
        }
        all.push_back(measure::measure_kind(plan, options.seeds, abilities, options.walks));
        print_results(all.back());
    }
    if (!options.page.empty()) {
        if (!files::write(options.page, measure::make_page(all, before))) {
            throw std::runtime_error("could not write " + options.page);
        }
        std::println("\nwrote {}", options.page);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::optional<Options> options = parse_options({argv + 1, argv + argc});
        if (!options) {
            std::print(stderr, "{}", kUsage);
            return 2;
        }
        return run(*options);
    } catch (const std::exception& error) {
        // std::println could throw.
        std::fputs("ersatsz-measure: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
