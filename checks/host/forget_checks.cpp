#include "forget_checks.h"
#include "admin.h"
#include "common/scripts.h"

#include "follower.h"
#include "older_world.h"

#include "common/check.h"
#include "game/column_store.h"
#include "game/commands.h"
#include "game/host.h"
#include "game/messages.h"
#include "record/variant.h"
#include "session/server.h"
#include "sim/ids.h"
#include "sim/object.h"
#include "sim/objects.h"
#include "store/store.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace hostcheck {

using check::expect;

namespace {

constexpr world::Sector kColumn{3, 0, -4};
constexpr sim::ObjectId kFirst = sim::IdAllocator::kFirstId;
constexpr double kNever = std::numeric_limits<double>::infinity();

// `number` gives the object its id.
sim::Object make_object(std::uint64_t number, std::uint64_t owner, sim::Value decays_at = {}) {
    sim::Object object{
        .id = kFirst + number,
        .kind = "crate",
        .owner = owner != 0 ? kFirst + owner : sim::ObjectId(),
        .position = {.sector = kColumn, .offset = {}},
        .values = {},
        .velocity = {},
    };
    sim::set_value(object.values, sim::kDecaysAt, std::move(decays_at));
    return object;
}

std::vector<std::uint64_t> get_numbers(const sim::ColumnContents& contents) {
    std::vector<std::uint64_t> numbers;
    numbers.reserve(contents.objects.size());
    for (const sim::Object& each : contents.objects) {
        numbers.push_back(each.id.value - kFirst.value);
    }
    return numbers;
}

void save(store::Store& store, game::ColumnStore& columns) {
    store::Batch batch;
    columns.save(batch, {});
    store.write(std::move(batch));
}

bool has_record(const store::Store& store) {
    return store.get("column/3/-4").has_value();
}

// At 100 seconds. Object 2 is inside 1, 5 inside 4 and 7 inside 6. Object 3 goes at
// 900 seconds, and 4 and 7 stay.
void put_to_sleep(game::ColumnStore& columns) {
    columns.forget_next(100);
    static_cast<void>(columns.load(kColumn));
    columns.set_filled(kColumn);
    columns.save(
        {
            .column = kColumn,
            .values = {},
            .objects =
                {
                    make_object(1, 0),
                    make_object(2, 1),
                    make_object(3, 0, 900.0),
                    make_object(4, 0, kNever),
                    make_object(5, 4),
                    make_object(6, 0),
                    make_object(7, 6, kNever),
                },
        },
        true);
}

void check_what_is_kept(const std::filesystem::path& folder) {
    const auto store = store::Store::open_to_write(folder / "kept");
    if (!store) {
        expect(false, "a store is made to forget in");
        return;
    }
    constexpr double kDue = 100.0 + game::kForgetSeconds;
    {
        game::ColumnStore columns(store->get(), 0, {});
        put_to_sleep(columns);
        columns.forget_next(kDue - 1);
        save(**store, columns);
    }
    game::ColumnStore columns(store->get(), kDue - 1, {});
    columns.forget_next(kDue - 1);
    const std::size_t before = columns.load(kColumn).objects.size();
    expect(before == 7 && !columns.get_waiting().contains(kColumn),
           "a column is not forgotten too soon");
    put_to_sleep(columns);
    save(**store, columns);
    game::ColumnStore soon(store->get(), kDue, {});
    expect(get_numbers(soon.load(kColumn)) == std::vector<std::uint64_t>{3, 4, 5, 6, 7} &&
               soon.get_waiting().contains(kColumn),
           "a column that wakes before its turn to be forgotten is forgotten first");
    game::ColumnStore again(store->get(), kDue, {});
    again.forget_next(kDue);
    save(**store, again);
    game::ColumnStore later(store->get(), kDue, {});
    expect(get_numbers(later.load(kColumn)) == std::vector<std::uint64_t>{3, 4, 5, 6, 7} &&
               later.get_waiting().contains(kColumn),
           "a forgotten column keeps what should stay, with what holds it or is in it, and lacks "
           "what the world places there, also after the world was closed");
    again.forget_next(900.0);
    save(**store, again);
    expect(get_numbers(again.load(kColumn)) == std::vector<std::uint64_t>{4, 5, 6, 7},
           "an object with a time goes when it comes, with nobody near");
}

void check_nothing_left(const std::filesystem::path& folder) {
    const auto store = store::Store::open_to_write(folder / "gone");
    if (!store) {
        expect(false, "a store is made to forget everything in");
        return;
    }
    game::ColumnStore columns(store->get(), 0, {});
    const sim::ColumnContents contents{
        .column = kColumn,
        .values = {},
        .objects = {make_object(1, 0)},
    };
    static_cast<void>(columns.load(kColumn));
    columns.set_filled(kColumn);
    store::Batch batch;
    columns.save(batch, {contents});
    (*store)->write(std::move(batch));
    columns.forget_next(2 * game::kForgetSeconds);
    expect(has_record(**store) && !columns.get_waiting().contains(kColumn),
           "a column with someone near is not forgotten");
    // As after a crash, with someone near at the start.
    game::ColumnStore crashed(store->get(), game::kForgetSeconds, {});
    crashed.forget_next(game::kForgetSeconds);
    expect(crashed.load(kColumn).objects.empty() && crashed.get_waiting().contains(kColumn),
           "a column that is forgotten is not read from the store again");
    crashed.save({.column = kColumn, .values = {}, .objects = {}}, true);
    save(**store, crashed);
    expect(!has_record(**store), "a column with nothing left has no record");
    // Values of the partition itself stay.
    const sim::Values values = {{"bridge", true}};
    columns.save({.column = kColumn, .values = values, .objects = {make_object(1, 0)}}, true);
    columns.forget_next(4 * game::kForgetSeconds);
    const sim::ColumnContents left = columns.load(kColumn);
    expect(left.values == values && left.objects.empty(),
           "a forgotten column keeps the values of its partition");
}

// The kind and place of an object.
using Seen = std::tuple<std::string, std::int32_t, std::int32_t, std::int32_t>;

// By id, without the player's character.
std::map<sim::ObjectId, Seen> find_all_objects(const sim::Simulation& simulation) {
    std::map<sim::ObjectId, Seen> seen;
    for (const sim::ObjectInfo& each : simulation.get_objects().collect_infos()) {
        if (!sim::is_character(each.id) && !each.owner) {
            const world::Cell at = world::get_cell(each.position);
            seen.emplace(each.id, Seen(each.kind, at.x, at.y, at.z));
        }
    }
    return seen;
}

std::vector<Seen> get_sorted(const std::map<sim::ObjectId, Seen>& seen) {
    std::vector<Seen> all;
    all.reserve(seen.size());
    for (const auto& [id, each] : seen) {
        all.push_back(each);
    }
    std::ranges::sort(all);
    return all;
}

struct Visit {
    std::map<sim::ObjectId, Seen> seen;
    bool in_step = false;
    // The way from just inside the first place to the character, in metres: a second
    // and a half after it joined, and at the end.
    world::Vec3 from_inside;
    world::Vec3 ends_from_inside;
};

// The scripts of the small game, with the gate of its hall this far in, and the hall this
// wide.
script::SharedScripts make_scripts(int gate, int width = 16) {
    script::Scripts scripts = *check::get_scripts();
    std::string& hall = scripts.at("dungeon/hall");
    const std::string_view gate_was = "local GATE = 24";
    hall.replace(hall.find(gate_was), gate_was.size(), std::format("local GATE = {}", gate));
    const std::string_view width_was = "local WIDTH, HEIGHT = 16, 10";
    hall.replace(hall.find(width_was), width_was.size(),
                 std::format("local WIDTH, HEIGHT = {}, 10", width));
    return std::make_shared<const script::Scripts>(std::move(scripts));
}

// A visit ends at the end of the way out, just inside the hall, by its north wall, or
// ten metres under the end of the way out, where there is neither rock nor a room.
enum class Goes : std::uint8_t { Out, Inside, Aside, Under };
constexpr float kUnder = 10.0F;
constexpr world::Vec3 kAside(4.0F, 0.0F, -3.0F);

// A visit can end with steps like this: go somewhere, or press a control.
struct Step {
    std::optional<Goes> goes;
    const char* pressed = nullptr;
    std::optional<bool> flies;
};

world::Position get_destination(Goes goes, const world::Land& land,
                                const places::Placement& placement) {
    switch (goes) {
    case Goes::Inside:
        return get_place_inside(land, placement);
    case Goes::Aside:
        return world::add_offset(get_place_inside(land, placement), kAside);
    case Goes::Under:
        return world::add_offset(get_way_out(land, placement), {0.0F, -kUnder, 0.0F});
    case Goes::Out:
        break;
    }
    return get_way_out(land, placement);
}

world::Vec3 measure_from_inside(const session::Server& host, const world::Land& land,
                                const places::Placement& placement) {
    world::Vec3 from_inside;
    for (const sim::ObjectInfo& object : host.get_simulation().get_objects().collect_infos()) {
        if (sim::is_character(object.id)) {
            from_inside = world::get_offset(get_place_inside(land, placement), object.position);
        }
    }
    return from_inside;
}

// Each step gets half a second.
void run_steps(session::Server& host, const world::Land& land, const places::Placement& placement,
               const std::vector<Step>& steps) {
    for (const Step& step : steps) {
        if (step.flies) {
            host.get_link()->to_host.emplace_back(
                game::SetMode{.seat = {1}, .mode = sim::kFlying, .on = *step.flies});
        }
        if (step.goes) {
            host.get_link()->to_host.emplace_back(game::MoveCharacter{
                .seat = {1},
                .feet = get_destination(*step.goes, land, placement),
            });
        }
        for (int tick = 0; tick < 30; ++tick) {
            const bool is_pressing = step.pressed != nullptr && tick < 2;
            host.get_link()->to_host.emplace_back(session::Input{
                .seat = {1},
                .input = is_pressing ? sim::make_input({step.pressed}) : sim::Input(),
                .tick = {},
            });
            host.run_tick();
        }
    }
}

// Opens the world, lets it run alone, and goes to the first place with the only character:
// out by its way out, or into its rooms. It then reloads `reloaded` and `repaired`, if given.
Visit make_visit(const std::shared_ptr<const land::MapLand>& map, const std::filesystem::path& keep,
                 int ticks_alone, const script::SharedScripts& scripts = check::get_scripts(),
                 Goes goes = Goes::Out, const script::SharedScripts& reloaded = nullptr,
                 const std::vector<Step>& steps = {},
                 const script::SharedScripts& repaired = nullptr) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(map, {.start = {}, .save_folder = keep, .block = 4, .levels = 11});
    if (!opened) {
        return {};
    }
    make_admin(*opened->state.store, "ann");
    const world::Land land = opened->level.land.value_or(world::Land());
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                           scripts, false, {},
                                           [next = std::deque{reloaded, repaired}] mutable {
                                               const script::SharedScripts found = next.front();
                                               next.pop_front();
                                               return found;
                                           }));
    Follower follower(host);
    for (int tick = 0; tick < ticks_alone; ++tick) {
        host.run_tick();
    }
    const bool is_new = host.get_simulation().get_tick() == timing::Tick{};
    host.get_link()->to_host.emplace_back(
        game::Login{.seat = {1}, .name = "ann", .proof = {1, 2, 3}, .create = true});
    host.get_link()->to_host.emplace_back(game::Join{
        .seat = {1},
        .character = is_new ? std::nullopt : std::optional<sim::CharacterId>({1}),
        .name = is_new ? "Ann" : "",
    });
    const auto run = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick) {
            host.run_tick();
        }
    };
    // The first place takes a second to appear. Its objects are near enough to the exit.
    run(90);
    places::Placement first;
    for (const session::HostMessage& each : sort_messages(host.get_link()).said) {
        if (const auto* shown = std::get_if<game::PlaceShown>(&each)) {
            first = shown->placement;
            break;
        }
    }
    const world::Vec3 from_inside = measure_from_inside(host, land, first);
    host.get_link()->to_host.emplace_back(
        game::MoveCharacter{.seat = {1}, .feet = get_destination(goes, land, first)});
    run(60);
    for (const script::SharedScripts& each : {reloaded, repaired}) {
        if (!each) {
            continue;
        }
        host.get_link()->to_host.emplace_back(game::Command{
            .seat = {1},
            .number = 1,
            .value = record::make_variant_value(game::AdminCommand(game::ReloadScripts())),
        });
        // The host soon forgets the old scripts, so it has to be followed meanwhile.
        for (int tick = 0; tick < 150; ++tick) {
            run(1);
            static_cast<void>(follower.is_in_step(host));
        }
    }
    run_steps(host, land, first, steps);
    // Only what is on the ground of the first place, which is the oldest object. The
    // planner may place another meanwhile, which depends on how fast it is.
    std::map<sim::ObjectId, Seen> seen = find_all_objects(host.get_simulation());
    if (!seen.empty()) {
        const Seen corner = seen.begin()->second;
        std::erase_if(seen, [&](const auto& each) {
            const std::int32_t east = std::get<1>(each.second) - std::get<1>(corner);
            const std::int32_t south = std::get<3>(each.second) - std::get<3>(corner);
            return east < 0 || east > 288 || south < 0 || south > 160;
        });
    }
    return {
        .seen = std::move(seen),
        .in_step = follower.is_in_step(host),
        .from_inside = from_inside,
        .ends_from_inside = measure_from_inside(host, land, first),
    };
}

void check_coming_back(const std::shared_ptr<const land::MapLand>& map,
                       const std::filesystem::path& keep) {
    const Visit first = make_visit(map, keep, 0);
    const auto count = [&](std::string_view kind) {
        return std::ranges::count_if(first.seen, [&](const auto& each) {
            return std::get<std::string>(each.second) == kind;
        });
    };
    expect(count("gate") > 0 && count("ball") > 0 && count("tower") > 0,
           "a player sees what the world places near them");
    const Visit soon = make_visit(map, keep, 5);
    expect(soon.seen == first.seen, "a world opened again soon is as it was");
    if (!make_world_older(keep, 3600)) {
        expect(false, "a world has a time to change");
        return;
    }
    const Visit later = make_visit(map, keep, 60);
    // The object that brings the place is there for good.
    const bool is_right = std::ranges::all_of(first.seen, [&](const auto& each) {
        return later.seen.contains(each.first) == (std::get<std::string>(each.second) == "tower");
    });
    expect(is_right && get_sorted(later.seen) == get_sorted(first.seen),
           "an hour later, the same things are in the same places, but new, except for the tower");
    expect(first.in_step && soon.in_step && later.in_step,
           "a follower gets what is made again, and matches the host");

    // Other scripts move the gate of each hall three metres further in.
    const Visit changed = make_visit(map, keep, 5, make_scripts(30));
    std::vector<Seen> moved = get_sorted(later.seen);
    for (Seen& each : moved) {
        std::get<1>(each) += std::get<std::string>(each) == "gate" ? 6 : 0;
    }
    std::ranges::sort(moved);
    const bool is_replaced = std::ranges::all_of(later.seen, [&](const auto& each) {
        return changed.seen.contains(each.first) == (std::get<std::string>(each.second) == "tower");
    });
    expect(is_replaced && get_sorted(changed.seen) == moved && changed.in_step,
           "a place that scripts now make differently has its objects replaced, and a "
           "follower matches the host");
    const Visit same = make_visit(map, keep, 5, make_scripts(30), Goes::Inside);
    expect(same.seen == changed.seen && same.in_step,
           "a place that is made as before keeps its objects");
    const auto get_length = [](const world::Vec3& way) { return std::hypot(way.x, way.y, way.z); };
    const Visit out = make_visit(map, keep, 5, make_scripts(36));
    expect(get_length(out.from_inside) < 1.0F && out.in_step,
           "whoever is in the rooms of a place that changed stays there, if that is still free");

    // The same change while the world runs, with the character beside the place.
    const Visit live = make_visit(map, keep, 5, make_scripts(36), Goes::Out, make_scripts(42));
    std::vector<Seen> moved_live = get_sorted(out.seen);
    for (Seen& each : moved_live) {
        std::get<1>(each) += std::get<std::string>(each) == "gate" ? 6 : 0;
    }
    std::ranges::sort(moved_live);
    const bool is_replaced_live = std::ranges::all_of(out.seen, [&](const auto& each) {
        return live.seen.contains(each.first) == (std::get<std::string>(each.second) == "tower");
    });
    expect(is_replaced_live && get_sorted(live.seen) == moved_live && live.in_step,
           "scripts that make a place differently can replace the others while the world "
           "runs, and a follower matches the host");
    const Visit calm = make_visit(map, keep, 5, make_scripts(42), Goes::Aside, make_scripts(42));
    expect(calm.seen == live.seen && calm.in_step,
           "reading the same scripts again leaves a place as it is");

    // A hall half as wide has rock where the character stands by the wall.
    const Visit narrow = make_visit(map, keep, 5, make_scripts(42, 8));
    const float nudged = get_length(narrow.from_inside - kAside);
    expect(nudged > 0.5F && nudged < 3.0F && std::abs(narrow.from_inside.z) < 2.0F &&
               narrow.in_step,
           "whoever is in rock after a place changed is put at the nearest free spot");

    // The character flies under the land, remembers that spot, and later goes back to it
    // on foot. Nothing there would hold it, and the physics engine cannot help.
    const std::vector<Step> remember = {
        {.goes = Goes::Under, .pressed = nullptr, .flies = true},
        {.goes = {}, .pressed = "bind", .flies = {}},
        {.goes = Goes::Out, .pressed = nullptr, .flies = false},
    };
    const Visit flown = make_visit(map, keep, 5, make_scripts(42, 8), Goes::Out, nullptr, remember);
    const Visit back = make_visit(map, keep, 5, make_scripts(42, 8), Goes::Out, nullptr,
                                  {{.goes = {}, .pressed = "fly_down", .flies = {}}});
    const float risen = back.ends_from_inside.y - (flown.ends_from_inside.y - kUnder);
    expect(risen > 2.0F && get_length(back.ends_from_inside - flown.ends_from_inside) < 15.0F &&
               back.in_step,
           "whoever goes back to a position under the land, where there is no room, arrives "
           "at the nearest free spot");
    const Visit landed = make_visit(map, keep, 5, make_scripts(42, 8), Goes::Out, nullptr,
                                    {
                                        {.goes = Goes::Under, .pressed = nullptr, .flies = true},
                                        {.goes = {}, .pressed = nullptr, .flies = false},
                                    });
    expect(landed.ends_from_inside.y - (flown.ends_from_inside.y - kUnder) > 2.0F && landed.in_step,
           "whoever stops flying under the land is put at the nearest free spot");

    // Scripts that cannot make the place at all, and then the old ones again.
    script::Scripts broken = *make_scripts(42, 8);
    std::string& hall = broken.at("dungeon/hall");
    const std::string_view attempts = "for attempt = 0, 100 do";
    hall.replace(hall.find(attempts), attempts.size(), "for attempt = 0, -1 do");
    const Visit repaired = make_visit(map, keep, 5, make_scripts(42, 8), Goes::Out,
                                      std::make_shared<const script::Scripts>(std::move(broken)),
                                      {}, make_scripts(42, 8));
    expect(repaired.seen == landed.seen && !repaired.seen.empty() && repaired.in_step,
           "a place that some scripts could not make is there again with better ones");
}

} // namespace

void check_forgetting(const std::shared_ptr<const land::MapLand>& map,
                      const std::filesystem::path& keep) {
    check_what_is_kept(keep / "columns");
    check_nothing_left(keep / "columns");
    check_coming_back(map, keep / "world_left");
}

} // namespace hostcheck
