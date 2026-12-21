#include "dungeon/plan.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// How many ways a room may have. Rooms are fitted on a square grid, so four
// is all there could be; one is left spare for the fitting, and the start
// gives one of its sides to the way in from outside. The goal has the one
// way it begins with.
constexpr std::size_t kMostWays = 3;
constexpr std::size_t kMostWaysAtStart = 2;

constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();

// Some keys: a bit for each.
using Keys = std::uint32_t;

constexpr Keys only(std::size_t key) {
    return Keys{1} << key;
}

// A room, and the keys held by whoever is in it.
struct Held {
    std::size_t room = 0;
    Keys keys = 0;
};

// Every room with every set of keys is numbered, to keep notes by.
std::size_t count_of(const Plan& plan) {
    return plan.rooms.size() << plan.keys.size();
}

std::size_t number_of(const Plan& plan, Held at) {
    return (at.room << plan.keys.size()) | at.keys;
}

std::size_t ways_at(const Plan& plan, std::size_t room) {
    return static_cast<std::size_t>(std::ranges::count_if(
        plan.ways, [room](const PlanWay& way) { return way.from == room || way.to == room; }));
}

bool takes_a_way(const Plan& plan, std::size_t room) {
    if (room == kPlanGoal) {
        return false;
    }
    return ways_at(plan, room) < (room == kPlanStart ? kMostWaysAtStart : kMostWays);
}

bool joined(const Plan& plan, std::size_t a, std::size_t b) {
    return std::ranges::any_of(plan.ways, [a, b](const PlanWay& way) {
        return (way.from == a && way.to == b) || (way.from == b && way.to == a);
    });
}

// The keys that lie in a room.
Keys keys_in(const Plan& plan, std::size_t room) {
    Keys keys = 0;
    for (std::size_t key = 0; key < plan.keys.size(); ++key) {
        if (plan.keys.at(key) == room) {
            keys |= only(key);
        }
    }
    return keys;
}

// The steps that can be taken out of a room by someone holding some keys.
// None can be taken out of the goal: whoever comes to it leaves the dungeon.
std::vector<PlanStep> steps_from(const Plan& plan, Held at) {
    std::vector<PlanStep> steps;
    if (at.room == kPlanGoal) {
        return steps;
    }
    for (std::size_t index = 0; index < plan.ways.size(); ++index) {
        const PlanWay& way = plan.ways.at(index);
        if (way.lock != kNoLock && (at.keys & only(way.lock)) == 0) {
            continue;
        }
        if (way.from == at.room) {
            steps.push_back({.way = index, .forwards = true});
        } else if (way.to == at.room && way.kind == WayKind::Open) {
            steps.push_back({.way = index, .forwards = false});
        }
    }
    return steps;
}

// Where someone can be after one thing done: a step taken, or one of the
// keys that lie in the room picked up. Nobody has to pick a key up.
std::vector<Held> next_from(const Plan& plan, Held at) {
    std::vector<Held> next;
    for (const PlanStep step : steps_from(plan, at)) {
        next.push_back({.room = come_to(plan, step), .keys = at.keys});
    }
    const Keys lying = keys_in(plan, at.room) & ~at.keys;
    for (std::size_t key = 0; key < plan.keys.size(); ++key) {
        if ((lying & only(key)) != 0) {
            next.push_back({.room = at.room, .keys = at.keys | only(key)});
        }
    }
    return next;
}

// How many things done each room with each set of keys is from the start
// with none, by number, or `kNowhere` if it cannot come about.
std::vector<std::size_t> things_away(const Plan& plan) {
    std::vector<std::size_t> away(count_of(plan), kNowhere);
    std::vector<Held> queue = {{.room = kPlanStart, .keys = 0}};
    away.at(number_of(plan, queue.front())) = 0;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const Held at = queue.at(head);
        for (const Held next : next_from(plan, at)) {
            if (away.at(number_of(plan, next)) == kNowhere) {
                away.at(number_of(plan, next)) = away.at(number_of(plan, at)) + 1;
                queue.push_back(next);
            }
        }
    }
    return away;
}

// How far each room is from the start, the nearest it can be whatever keys
// are held, or `kNowhere` if it cannot be reached.
std::vector<std::size_t> rooms_away(const Plan& plan) {
    const std::vector<std::size_t> things = things_away(plan);
    std::vector<std::size_t> away(plan.rooms.size(), kNowhere);
    for (std::size_t number = 0; number < things.size(); ++number) {
        const std::size_t room = number >> plan.keys.size();
        away.at(room) = std::min(away.at(room), things.at(number));
    }
    return away;
}

// Which rooms with which keys the goal can be reached from, by number: the
// goal itself, and back from there to whatever leads to it.
std::vector<bool> leads_to_goal(const Plan& plan) {
    const std::size_t count = count_of(plan);
    std::vector<std::vector<std::size_t>> from(count);
    for (std::size_t number = 0; number < count; ++number) {
        const Held at = {
            .room = number >> plan.keys.size(),
            .keys = static_cast<Keys>(number & (only(plan.keys.size()) - 1)),
        };
        for (const Held next : next_from(plan, at)) {
            from.at(number_of(plan, next)).push_back(number);
        }
    }
    std::vector<bool> leads(count, false);
    std::vector<std::size_t> queue;
    for (std::size_t number = 0; number < count; ++number) {
        if (number >> plan.keys.size() == kPlanGoal) {
            leads.at(number) = true;
            queue.push_back(number);
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        for (const std::size_t before : from.at(queue.at(head))) {
            if (!leads.at(before)) {
                leads.at(before) = true;
                queue.push_back(before);
            }
        }
    }
    return leads;
}

// Whether a plan is put together as one must be: the goal has one way and
// that leads into it, and each lock has one door, on an open way, and a key
// that lies in a room other than the goal.
bool well_made(const Plan& plan) {
    if (plan.rooms.size() <= kPlanGoal || plan.keys.size() > kMostLocks) {
        return false;
    }
    const bool ends =
        ways_at(plan, kPlanGoal) == 1 &&
        std::ranges::none_of(plan.ways, [](const PlanWay& way) { return way.from == kPlanGoal; });
    std::vector<std::size_t> doors(plan.keys.size(), 0);
    for (const PlanWay& way : plan.ways) {
        if (way.lock == kNoLock) {
            continue;
        }
        if (way.lock >= plan.keys.size() || way.kind != WayKind::Open) {
            return false;
        }
        doors.at(way.lock) += 1;
    }
    const bool keyed = std::ranges::all_of(plan.keys, [&plan](std::size_t room) {
        return room < plan.rooms.size() && room != kPlanGoal;
    });
    return ends && keyed &&
           std::ranges::all_of(doors, [](std::size_t count) { return count == 1; });
}

// Someone who picks up every key they come to, in a room: with the keys of
// that room in hand.
Held arrived(const Plan& plan, std::size_t room, Keys keys) {
    return {.room = room, .keys = keys | keys_in(plan, room)};
}

// The shortest walk from a room, by someone who picks up every key they come
// to, that ends with a step that is wanted; or nothing if there is none.
std::vector<PlanStep> walk_to(const Plan& plan, Held from,
                              const std::function<bool(PlanStep, Held)>& wanted) {
    // How each room with each set of keys was first come to, and from where.
    std::vector<PlanStep> by(count_of(plan));
    std::vector<std::size_t> before(count_of(plan), kNowhere);
    std::vector<bool> seen(count_of(plan), false);
    std::vector<Held> queue = {from};
    seen.at(number_of(plan, from)) = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const Held at = queue.at(head);
        for (const PlanStep step : steps_from(plan, at)) {
            const Held next = arrived(plan, come_to(plan, step), at.keys);
            if (wanted(step, next)) {
                std::vector<PlanStep> walk = {step};
                for (std::size_t number = number_of(plan, at); before.at(number) != kNowhere;
                     number = before.at(number)) {
                    walk.push_back(by.at(number));
                }
                std::ranges::reverse(walk);
                return walk;
            }
            if (!seen.at(number_of(plan, next))) {
                seen.at(number_of(plan, next)) = true;
                by.at(number_of(plan, next)) = step;
                before.at(number_of(plan, next)) = number_of(plan, at);
                queue.push_back(next);
            }
        }
    }
    return {};
}

// The ways that someone in a room, who picks up every key they come to, can
// still take, now or after going on.
std::vector<bool> ways_ahead(const Plan& plan, Held from) {
    std::vector<bool> ahead(plan.ways.size(), false);
    std::vector<bool> seen(count_of(plan), false);
    std::vector<Held> queue = {from};
    seen.at(number_of(plan, from)) = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const Held at = queue.at(head);
        for (const PlanStep step : steps_from(plan, at)) {
            ahead.at(step.way) = true;
            const Held next = arrived(plan, come_to(plan, step), at.keys);
            if (!seen.at(number_of(plan, next))) {
                seen.at(number_of(plan, next)) = true;
                queue.push_back(next);
            }
        }
    }
    return ahead;
}

std::size_t add_room(Plan& plan) {
    plan.rooms.push_back(RoomKind::Plain);
    return plan.rooms.size() - 1;
}

// One of some things, by chance. There has to be one.
std::size_t one_of(const std::vector<std::size_t>& things, chance::Stream& chance) {
    return things.at(chance.below(static_cast<std::uint32_t>(things.size())));
}

// A way made longer: a room is put in the middle of it. A drop stays a
// drop, at one end of the way or the other, and a door stays where it was,
// at the way's first room.
bool lengthen(Plan& plan, chance::Stream& chance) {
    const std::size_t index = chance.below(static_cast<std::uint32_t>(plan.ways.size()));
    const PlanWay way = plan.ways.at(index);
    const std::size_t room = add_room(plan);
    const bool drop_first = way.kind == WayKind::Drop && chance.below(2) == 0;
    const bool drop_last = way.kind == WayKind::Drop && !drop_first;
    plan.ways.at(index) = {
        .from = way.from,
        .to = room,
        .kind = drop_first ? WayKind::Drop : WayKind::Open,
        .lock = way.lock,
    };
    plan.ways.push_back({
        .from = room,
        .to = way.to,
        .kind = drop_last ? WayKind::Drop : WayKind::Open,
        .lock = kNoLock,
    });
    return true;
}

// A room off to one side, that leads nowhere else.
bool branch(Plan& plan, chance::Stream& chance) {
    std::vector<std::size_t> rooms;
    for (std::size_t room = 0; room < plan.rooms.size(); ++room) {
        if (takes_a_way(plan, room)) {
            rooms.push_back(room);
        }
    }
    if (rooms.empty()) {
        return false;
    }
    const std::size_t from = one_of(rooms, chance);
    const std::size_t room = add_room(plan);
    plan.ways.push_back({.from = from, .to = room, .kind = WayKind::Open, .lock = kNoLock});
    return true;
}

// Two ways round: an open way with no door becomes two, each through a room
// of its own.
bool go_round(Plan& plan, chance::Stream& chance, std::size_t most_rooms) {
    std::vector<std::size_t> ways;
    for (std::size_t index = 0; index < plan.ways.size(); ++index) {
        const PlanWay& way = plan.ways.at(index);
        if (way.kind == WayKind::Open && way.lock == kNoLock && takes_a_way(plan, way.from) &&
            takes_a_way(plan, way.to)) {
            ways.push_back(index);
        }
    }
    if (ways.empty() || plan.rooms.size() + 2 > most_rooms) {
        return false;
    }
    const std::size_t index = one_of(ways, chance);
    const PlanWay way = plan.ways.at(index);
    const std::size_t one = add_room(plan);
    const std::size_t other = add_room(plan);
    plan.ways.at(index) = {.from = way.from, .to = one, .kind = WayKind::Open, .lock = kNoLock};
    plan.ways.push_back({.from = one, .to = way.to, .kind = WayKind::Open, .lock = kNoLock});
    plan.ways.push_back({.from = way.from, .to = other, .kind = WayKind::Open, .lock = kNoLock});
    plan.ways.push_back({.from = other, .to = way.to, .kind = WayKind::Open, .lock = kNoLock});
    return true;
}

// A drop from a room further in to one nearer the start: a quick way back,
// and never a quick way on.
bool overlook(Plan& plan, chance::Stream& chance) {
    const std::vector<std::size_t> away = rooms_away(plan);
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (std::size_t from = 0; from < plan.rooms.size(); ++from) {
        for (std::size_t to = 0; to < plan.rooms.size(); ++to) {
            if (away.at(to) < away.at(from) && away.at(from) != kNowhere &&
                takes_a_way(plan, from) && takes_a_way(plan, to) && !joined(plan, from, to)) {
                pairs.emplace_back(from, to);
            }
        }
    }
    if (pairs.empty()) {
        return false;
    }
    const auto [from, to] = pairs.at(chance.below(static_cast<std::uint32_t>(pairs.size())));
    plan.ways.push_back({.from = from, .to = to, .kind = WayKind::Drop, .lock = kNoLock});
    return true;
}

// The rooms that can be reached from the start, whatever is picked up.
std::vector<std::size_t> rooms_reached(const Plan& plan) {
    const std::vector<std::size_t> away = rooms_away(plan);
    std::vector<std::size_t> rooms;
    for (std::size_t room = 0; room < plan.rooms.size(); ++room) {
        if (away.at(room) != kNowhere) {
            rooms.push_back(room);
        }
    }
    return rooms;
}

// A locked door on an open way, and its key. The way is one that the goal
// cannot be reached without, if there is one, so that the door is in the
// way. The key lies where it can be got to with the door shut: in a room of
// its own off one of those rooms, one time in two, and otherwise at a dead
// end if there is one, so that getting it is a little out of the way; and
// not in sight of its own door, if that can be helped.
bool lock(Plan& plan, chance::Stream& chance, std::size_t most_rooms) {
    if (plan.keys.size() >= std::min(kMostLocks, most_rooms / 4)) {
        return false;
    }
    const std::size_t key = plan.keys.size();
    // Until it is put somewhere the key is nowhere, and its door stays shut.
    plan.keys.push_back(kNowhere);
    std::vector<std::size_t> ways;
    std::vector<std::size_t> in_the_way;
    for (std::size_t index = 0; index < plan.ways.size(); ++index) {
        PlanWay& way = plan.ways.at(index);
        if (way.kind != WayKind::Open || way.lock != kNoLock) {
            continue;
        }
        ways.push_back(index);
        way.lock = key;
        if (rooms_away(plan).at(kPlanGoal) == kNowhere) {
            in_the_way.push_back(index);
        }
        way.lock = kNoLock;
    }
    if (ways.empty()) {
        plan.keys.pop_back();
        return false;
    }
    const std::size_t door = one_of(in_the_way.empty() ? ways : in_the_way, chance);
    plan.ways.at(door).lock = key;

    // Where the key can lie: not in the goal, and not in a room the door
    // itself is in, if there is anywhere else.
    std::vector<std::size_t> rooms = rooms_reached(plan);
    std::erase(rooms, kPlanGoal);
    std::vector<std::size_t> apart = rooms;
    std::erase(apart, plan.ways.at(door).from);
    std::erase(apart, plan.ways.at(door).to);
    if (!apart.empty()) {
        rooms = std::move(apart);
    }
    std::vector<std::size_t> hosts;
    std::vector<std::size_t> dead_ends;
    for (const std::size_t room : rooms) {
        if (takes_a_way(plan, room)) {
            hosts.push_back(room);
        }
        if (room != kPlanStart && ways_at(plan, room) == 1) {
            dead_ends.push_back(room);
        }
    }
    if (!hosts.empty() && plan.rooms.size() < most_rooms && chance.below(2) == 0) {
        const std::size_t from = one_of(hosts, chance);
        const std::size_t room = add_room(plan);
        plan.ways.push_back({.from = from, .to = room, .kind = WayKind::Open, .lock = kNoLock});
        plan.keys.at(key) = room;
    } else {
        plan.keys.at(key) = one_of(dead_ends.empty() ? rooms : dead_ends, chance);
    }
    return true;
}

// One rule, chosen by chance: of ten chances, three make a way longer, two
// put a room to one side, one makes two ways round, two a drop back and two
// a locked door. Whether it could be applied.
bool apply_a_rule(Plan& plan, chance::Stream& chance, std::size_t most_rooms) {
    const std::uint32_t which = chance.below(10);
    if (which < 3) {
        return lengthen(plan, chance);
    }
    if (which < 5) {
        return branch(plan, chance);
    }
    if (which < 6) {
        return go_round(plan, chance, most_rooms);
    }
    if (which < 8) {
        return overlook(plan, chance);
    }
    return lock(plan, chance, most_rooms);
}

} // namespace

std::size_t left_by(const Plan& plan, PlanStep step) {
    const PlanWay& way = plan.ways.at(step.way);
    return step.forwards ? way.from : way.to;
}

std::size_t come_to(const Plan& plan, PlanStep step) {
    const PlanWay& way = plan.ways.at(step.way);
    return step.forwards ? way.to : way.from;
}

Plan first_plan() {
    const PlanWay way = {
        .from = kPlanStart,
        .to = kPlanGoal,
        .kind = WayKind::Open,
        .lock = kNoLock,
    };
    return {.rooms = {RoomKind::Start, RoomKind::Goal}, .ways = {way}, .keys = {}};
}

Plan made_plan(std::uint64_t seed, std::size_t most_rooms) {
    Plan plan = first_plan();
    chance::Stream chance(seed);
    // A third to two thirds as many rules as there may be rooms: four to
    // eight for twelve. A rule that cannot be applied does not count, nor
    // one that leaves a plan that is not sound, or that has no walk that
    // takes every way of it: another is chosen. A way can always be made
    // longer, which keeps a plan sound and adds only a room to walk through,
    // so that ends.
    const auto third = static_cast<std::uint32_t>(most_rooms / 3);
    std::uint32_t rules = third + chance.below(third + 1);
    while (rules > 0 && plan.rooms.size() < most_rooms) {
        Plan grown = plan;
        if (apply_a_rule(grown, chance, most_rooms) && sound(grown) && toured_whole(grown)) {
            plan = std::move(grown);
            rules -= 1;
        }
    }
    return plan;
}

bool sound(const Plan& plan) {
    if (!well_made(plan)) {
        return false;
    }
    const std::vector<std::size_t> away = things_away(plan);
    const std::vector<bool> leads = leads_to_goal(plan);
    for (std::size_t number = 0; number < away.size(); ++number) {
        if (away.at(number) != kNowhere && !leads.at(number)) {
            return false;
        }
    }
    return true;
}

std::vector<PlanStep> tour(const Plan& plan) {
    if (!sound(plan)) {
        return {};
    }
    std::vector<bool> walked(plan.ways.size(), false);
    std::vector<PlanStep> steps;
    Held at = arrived(plan, kPlanStart, 0);
    const auto take = [&](const std::vector<PlanStep>& walk) {
        for (const PlanStep step : walk) {
            walked.at(step.way) = true;
            steps.push_back(step);
            at = arrived(plan, come_to(plan, step), at.keys);
        }
    };
    // To the nearest way not yet taken, over and over, leaving the way into
    // the goal for last: and of those, the nearest that does not leave
    // another out of reach, if there is one. A way that cannot be come to
    // from here is left.
    const auto untaken = [&](PlanStep step) {
        return !walked.at(step.way) && come_to(plan, step) != kPlanGoal;
    };
    const auto loses_nothing = [&](PlanStep step, Held after) {
        const std::vector<bool> ahead = ways_ahead(plan, after);
        for (std::size_t way = 0; way < plan.ways.size(); ++way) {
            if (!walked.at(way) && way != step.way && !ahead.at(way)) {
                return false;
            }
        }
        return true;
    };
    for (;;) {
        std::vector<PlanStep> walk = walk_to(plan, at, [&](PlanStep step, Held after) {
            return untaken(step) && loses_nothing(step, after);
        });
        if (walk.empty()) {
            walk = walk_to(plan, at, [&](PlanStep step, Held /*after*/) { return untaken(step); });
        }
        if (walk.empty()) {
            break;
        }
        take(walk);
    }
    take(walk_to(plan, at, [&plan](PlanStep step, Held /*after*/) {
        return come_to(plan, step) == kPlanGoal;
    }));
    return steps;
}

bool toured_whole(const Plan& plan) {
    std::vector<bool> walked(plan.ways.size(), false);
    for (const PlanStep step : tour(plan)) {
        walked.at(step.way) = true;
    }
    return !plan.ways.empty() && std::ranges::all_of(walked, [](bool was) { return was; });
}

} // namespace dungeon
