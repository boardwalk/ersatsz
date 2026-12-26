#include "page.h"

#include "looks.h"
#include "routes.h"
#include "work/work.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace measure {

namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
// NOLINTNEXTLINE(modernize-avoid-c-arrays)
constexpr char kPage[] = {
#embed "page.html"
    ,
    '\0',
};
#pragma clang diagnostic pop

// Lines of the page. The data goes between them.
constexpr std::string_view kNowMark = "<script type=\"application/json\" id=\"now\">\n";
constexpr std::string_view kBeforeMark = "<script type=\"application/json\" id=\"before\">\n";
constexpr std::string_view kEndMark = "\n</script>";

// More would make the page slow and large.
constexpr std::size_t kDrawn = 20;
// The pictures have a square for each metre.
constexpr std::int32_t kEvery = 2; // cells
// A route colours the squares up to this far beside it.
constexpr std::int32_t kBeside = 2; // cells

std::string join_numbers(const std::vector<int>& numbers) {
    std::string text = "[";
    for (const int number : numbers) {
        std::format_to(std::back_inserter(text), "{}{}", text.size() > 1 ? "," : "", number);
    }
    return text + "]";
}

std::string join(const std::vector<std::string>& parts) {
    std::string text = "[";
    for (const std::string& part : parts) {
        text += (text.size() > 1 ? "," : "") + part;
    }
    return text + "]";
}

// Returns a bit for each player that comes by, for every spot.
std::vector<unsigned> find_visitors(const Measured& measured) {
    const Map& map = measured.map;
    std::vector<unsigned> visitors(map.spots.size(), 0);
    for (std::size_t player = 0; player < measured.played.players.size(); ++player) {
        for (const SpotIndex at : measured.played.players.at(player).route.spots) {
            const Spot& spot = map.spots.at(at);
            for (std::int32_t z = spot.z - kBeside; z <= spot.z + kBeside; ++z) {
                for (std::int32_t x = spot.x - kBeside; x <= spot.x + kBeside; ++x) {
                    for (const SpotIndex near : map.get_spots_at(x, z)) {
                        const bool is_level =
                            std::abs(map.spots.at(near).height - spot.height) <= 2.0F;
                        visitors.at(near) |= is_level ? 1U << player : 0U;
                    }
                }
            }
        }
    }
    return visitors;
}

// The rooms and passages in the order that the fighter enters them, and then the rest.
std::vector<std::int32_t> find_all_spaces(const Measured& measured) {
    std::vector<std::int32_t> spaces =
        find_spaces(measured.map, measured.played.players.back().route);
    for (std::int32_t space = 0; std::cmp_less(space, measured.map.space_count); ++space) {
        if (!std::ranges::contains(spaces, space)) {
            spaces.push_back(space);
        }
    }
    return spaces;
}

// Returns how much the view from each spot differs from every one that `memory` has, or
// that was seen on the way. In hundredths, and at most 100. Remembers the dungeon.
std::vector<int> measure_newness(const Measured& measured, const std::vector<Look>& looks,
                                 Memory& memory) {
    const Map& map = measured.map;
    std::vector<std::vector<int>> by_space(looks.size());
    for (const std::int32_t space : find_all_spaces(measured)) {
        const Look& look = looks.at(static_cast<std::size_t>(space));
        for (const View& view : look.views) {
            const float difference = std::min(memory.compare(view), 1.0F);
            by_space.at(static_cast<std::size_t>(space))
                .push_back(static_cast<int>(std::lround(difference * 100.0F)));
        }
        static_cast<void>(memory.add(look));
    }
    // Views are further apart than the squares, so each takes the nearest one.
    std::vector<int> newness(map.spots.size(), 0);
    for (std::size_t index = 0; index < map.spots.size(); ++index) {
        const Spot& spot = map.spots.at(index);
        if (spot.space < 0) {
            continue;
        }
        const Look& look = looks.at(static_cast<std::size_t>(spot.space));
        float nearest = std::numeric_limits<float>::max();
        for (std::size_t view = 0; view < look.views.size(); ++view) {
            const Spot& seen = map.spots.at(look.spots.at(view));
            const float away = std::abs(static_cast<float>(seen.x - spot.x)) +
                               std::abs(static_cast<float>(seen.z - spot.z)) +
                               std::abs(seen.height - spot.height);
            if (away < nearest) {
                nearest = away;
                newness.at(index) = by_space.at(static_cast<std::size_t>(spot.space)).at(view);
            }
        }
    }
    return newness;
}

struct Mark {
    std::string_view name;
    float x = 0.0F;
    float height = 0.0F;
    float z = 0.0F;
};

std::vector<std::string> find_marks(const Map& map) {
    std::vector<Mark> marks;
    const auto add_spot = [&](std::string_view name, const Spot& spot) {
        marks.push_back({
            .name = name,
            .x = static_cast<float>(spot.x),
            .height = spot.height,
            .z = static_cast<float>(spot.z),
        });
    };
    add_spot("in", map.spots.at(map.start));
    const auto exit = std::ranges::find_if(map.spots, &Spot::is_exit);
    if (exit != map.spots.end()) {
        add_spot("out", *exit);
    }
    for (const Gift& gift : map.gifts) {
        const bool is_key = (gift.mark & map.get_door_marks()) != 0;
        marks.push_back({
            .name = is_key ? "key" : "chest",
            .x = gift.place.x,
            .height = gift.place.y,
            .z = gift.place.z,
        });
    }
    std::vector<std::string> texts;
    texts.reserve(marks.size());
    for (const Mark& mark : marks) {
        texts.push_back(std::format(R"({{"name":"{}","x":{:.1f},"y":{:.1f},"z":{:.1f}}})",
                                    mark.name, mark.x, mark.height, mark.z));
    }
    return texts;
}

// The slow part of describing a dungeon, which needs no other one.
struct Prepared {
    std::vector<Look> looks;
    std::vector<int> newness;
};

Prepared prepare_dungeon(const Measured& measured) {
    Prepared prepared{.looks = gather_looks(measured.map), .newness = {}};
    Memory nothing;
    prepared.newness = measure_newness(measured, prepared.looks, nothing);
    return prepared;
}

std::string describe_dungeon(const Measured& measured, const Prepared& prepared, Memory& memory) {
    const Map& map = measured.map;
    const std::vector<unsigned> visitors = find_visitors(measured);
    const std::vector<int> newness_after_others = measure_newness(measured, prepared.looks, memory);
    std::vector<int> x;
    std::vector<int> y;
    std::vector<int> z;
    std::vector<int> spaces;
    std::vector<int> who;
    std::vector<int> fresh;
    std::vector<int> later;
    for (std::size_t index = 0; index < map.spots.size(); ++index) {
        const Spot& spot = map.spots.at(index);
        if (spot.x % kEvery == 0 && spot.z % kEvery == 0) {
            x.push_back(spot.x);
            y.push_back(static_cast<int>(std::lround(spot.height)));
            z.push_back(spot.z);
            spaces.push_back(spot.space);
            who.push_back(static_cast<int>(visitors.at(index)));
            fresh.push_back(prepared.newness.at(index));
            later.push_back(newness_after_others.at(index));
        }
    }
    std::vector<std::string> names;
    names.reserve(measured.made.room_names.size());
    for (const std::string& name : measured.made.room_names) {
        names.push_back(std::format(R"("{}")", name));
    }
    return std::format(
        R"({{"seed":{},"size":[{},{},{}],"rooms":{},"marks":{},"x":{},"y":{},"z":{},"space":{},"who":{},"fresh":{},"later":{}}})",
        measured.seed, map.size.x, map.size.y, map.size.z, join(names), join(find_marks(map)),
        join_numbers(x), join_numbers(y), join_numbers(z), join_numbers(spaces), join_numbers(who),
        join_numbers(fresh), join_numbers(later));
}

std::string describe_measures(const std::vector<Measured>& dungeons) {
    std::vector<std::vector<Measure>> all;
    all.reserve(dungeons.size());
    for (const Measured& each : dungeons) {
        all.push_back(make_measures(each.map, each.played));
    }
    std::vector<std::string> texts;
    for (std::size_t index = 0; !all.empty() && index < all.front().size(); ++index) {
        std::vector<std::string> values;
        values.reserve(all.size());
        for (const std::vector<Measure>& each : all) {
            values.push_back(std::format("{:.2f}", each.at(index).value));
        }
        texts.push_back(std::format(R"({{"name":"{}","unit":"{}","values":{}}})",
                                    all.front().at(index).name, all.front().at(index).unit,
                                    join(values)));
    }
    return join(texts);
}

std::string describe_results(const Results& results, const std::vector<Prepared>& prepared) {
    std::vector<int> seeds;
    std::vector<std::string> drawn;
    Memory memory;
    for (const Measured& each : results.dungeons) {
        seeds.push_back(static_cast<int>(each.seed));
        if (drawn.size() < prepared.size()) {
            drawn.push_back(describe_dungeon(each, prepared.at(drawn.size()), memory));
        }
    }
    std::vector<int> impossible;
    impossible.reserve(results.impossible.size());
    for (const std::uint64_t seed : results.impossible) {
        impossible.push_back(static_cast<int>(seed));
    }
    std::vector<std::string> players;
    if (!results.dungeons.empty()) {
        for (const Player& player : results.dungeons.front().played.players) {
            players.push_back(std::format(R"("{}")", player.name));
        }
    }
    std::vector<std::string> row;
    row.reserve(results.new_in_row.size());
    for (const double share : results.new_in_row) {
        row.push_back(std::format("{:.3f}", share));
    }
    return std::format(
        R"({{"kind":"{}","players":{},"seeds":{},"impossible":{},"measures":{},"row":{},"dungeons":{}}})",
        results.kind, join(players), join_numbers(seeds), join_numbers(impossible),
        describe_measures(results.dungeons), join(row), join(drawn));
}

void insert_after(std::string& page, std::string_view mark, std::string_view data) {
    page.insert(page.find(mark) + mark.size(), data);
}

} // namespace

std::string make_page(const std::vector<Results>& all, std::string_view before) {
    std::vector<std::vector<work::Task<Prepared>>> preparing(all.size());
    for (std::size_t kind = 0; kind < all.size(); ++kind) {
        for (const Measured& each : all.at(kind).dungeons) {
            if (each.seed <= kDrawn) {
                preparing.at(kind).push_back(
                    work::start_task([&each] { return prepare_dungeon(each); }));
            }
        }
    }
    std::vector<work::Task<std::string>> tasks;
    tasks.reserve(all.size());
    for (std::size_t kind = 0; kind < all.size(); ++kind) {
        std::vector<Prepared> prepared;
        prepared.reserve(preparing.at(kind).size());
        for (work::Task<Prepared>& task : preparing.at(kind)) {
            prepared.push_back(task.take());
        }
        tasks.push_back(work::start_task([&results = all.at(kind), prepared = std::move(prepared)] {
            return describe_results(results, prepared);
        }));
    }
    std::vector<std::string> kinds;
    kinds.reserve(tasks.size());
    for (work::Task<std::string>& task : tasks) {
        kinds.push_back(task.take());
    }
    std::string page(kPage);
    insert_after(page, kNowMark, join(kinds));
    insert_after(page, kBeforeMark, before.empty() ? "[]" : before);
    return page;
}

std::optional<std::string> find_page_data(std::string_view page) {
    const std::size_t mark = page.find(kNowMark);
    if (mark == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t from = mark + kNowMark.size();
    const std::size_t end = page.find(kEndMark, from);
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    return std::string(page.substr(from, end - from));
}

} // namespace measure
