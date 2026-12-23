#include "dungeon/plan.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <ranges>
#include <utility>
#include <vector>

namespace dungeon {

namespace {

// The lattice allows four for each room. One is left free to make fitting
// easier, and the start also needs a side for the entrance.
constexpr std::size_t kMaxPassages = 3;
constexpr std::size_t kMaxPassagesAtStart = 2;

constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();

// One bit for each key.
using Keys = std::uint32_t;

constexpr Keys get_key_bit(std::size_t key) {
    return Keys{1} << key;
}

// The player's room and the keys they have.
struct State {
    std::size_t room = 0;
    Keys keys = 0;
};

std::size_t count_states(const Plan& plan) {
    return plan.rooms.size() << plan.keys.size();
}

std::size_t get_state_index(const Plan& plan, State state) {
    return (state.room << plan.keys.size()) | state.keys;
}

std::size_t count_passages(const Plan& plan, std::size_t room) {
    return static_cast<std::size_t>(
        std::ranges::count_if(plan.passages, [room](const Passage& passage) {
            return passage.from == room || passage.to == room;
        }));
}

bool can_add_passage(const Plan& plan, std::size_t room) {
    if (room == kGoalRoom) {
        return false;
    }
    return count_passages(plan, room) < (room == kStartRoom ? kMaxPassagesAtStart : kMaxPassages);
}

bool is_connected(const Plan& plan, std::size_t a, std::size_t b) {
    return std::ranges::any_of(plan.passages, [a, b](const Passage& passage) {
        return (passage.from == a && passage.to == b) || (passage.from == b && passage.to == a);
    });
}

Keys get_keys_in_room(const Plan& plan, std::size_t room) {
    Keys keys = 0;
    for (std::size_t key = 0; key < plan.keys.size(); ++key) {
        if (plan.keys.at(key) == room) {
            keys |= get_key_bit(key);
        }
    }
    return keys;
}

std::vector<Step> find_steps(const Plan& plan, State state) {
    std::vector<Step> steps;
    if (state.room == kGoalRoom) {
        return steps;
    }
    for (std::size_t index = 0; index < plan.passages.size(); ++index) {
        const Passage& passage = plan.passages.at(index);
        if (passage.lock != kNoLock && (state.keys & get_key_bit(passage.lock)) == 0) {
            continue;
        }
        if (passage.from == state.room) {
            steps.push_back({.passage = index, .forwards = true});
        } else if (passage.to == state.room && passage.kind == PassageKind::Open) {
            steps.push_back({.passage = index, .forwards = false});
        }
    }
    return steps;
}

// A move is a step, or picking up a key. Players may leave keys behind.
std::vector<State> find_next_states(const Plan& plan, State state) {
    std::vector<State> states;
    for (const Step step : find_steps(plan, state)) {
        states.push_back({.room = get_room_after(plan, step), .keys = state.keys});
    }
    const Keys keys_here = get_keys_in_room(plan, state.room) & ~state.keys;
    for (std::size_t key = 0; key < plan.keys.size(); ++key) {
        if ((keys_here & get_key_bit(key)) != 0) {
            states.push_back({.room = state.room, .keys = state.keys | get_key_bit(key)});
        }
    }
    return states;
}

std::vector<std::size_t> count_moves_to_states(const Plan& plan) {
    std::vector<std::size_t> moves(count_states(plan), kNowhere);
    std::vector<State> queue = {{.room = kStartRoom, .keys = 0}};
    moves.at(get_state_index(plan, queue.front())) = 0;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const State state = queue.at(head);
        for (const State next : find_next_states(plan, state)) {
            if (moves.at(get_state_index(plan, next)) == kNowhere) {
                moves.at(get_state_index(plan, next)) = moves.at(get_state_index(plan, state)) + 1;
                queue.push_back(next);
            }
        }
    }
    return moves;
}

std::vector<std::size_t> count_moves_to_rooms(const Plan& plan) {
    const std::vector<std::size_t> state_moves = count_moves_to_states(plan);
    std::vector<std::size_t> moves(plan.rooms.size(), kNowhere);
    for (std::size_t index = 0; index < state_moves.size(); ++index) {
        const std::size_t room = index >> plan.keys.size();
        moves.at(room) = std::min(moves.at(room), state_moves.at(index));
    }
    return moves;
}

std::vector<bool> find_states_leading_to_goal(const Plan& plan) {
    const std::size_t count = count_states(plan);
    std::vector<std::vector<std::size_t>> previous_states(count);
    for (std::size_t index = 0; index < count; ++index) {
        const State state = {
            .room = index >> plan.keys.size(),
            .keys = static_cast<Keys>(index & (get_key_bit(plan.keys.size()) - 1)),
        };
        for (const State next : find_next_states(plan, state)) {
            previous_states.at(get_state_index(plan, next)).push_back(index);
        }
    }
    std::vector<bool> leads_to_goal(count, false);
    std::vector<std::size_t> queue;
    for (std::size_t index = 0; index < count; ++index) {
        if (index >> plan.keys.size() == kGoalRoom) {
            leads_to_goal.at(index) = true;
            queue.push_back(index);
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        for (const std::size_t previous : previous_states.at(queue.at(head))) {
            if (!leads_to_goal.at(previous)) {
                leads_to_goal.at(previous) = true;
                queue.push_back(previous);
            }
        }
    }
    return leads_to_goal;
}

// Checks the goal, the doors and the keys, but not if the plan can be solved.
bool is_well_formed(const Plan& plan) {
    if (plan.rooms.size() <= kGoalRoom || plan.keys.size() > kMaxLocks) {
        return false;
    }
    const bool has_end = count_passages(plan, kGoalRoom) == 1 &&
                         std::ranges::none_of(plan.passages, [](const Passage& passage) {
                             return passage.from == kGoalRoom;
                         });
    std::vector<std::size_t> door_counts(plan.keys.size(), 0);
    for (const Passage& passage : plan.passages) {
        if (passage.lock == kNoLock) {
            continue;
        }
        if (passage.lock >= plan.keys.size() || passage.kind != PassageKind::Open) {
            return false;
        }
        door_counts.at(passage.lock) += 1;
    }
    const bool has_keys = std::ranges::all_of(plan.keys, [&plan](std::size_t room) {
        return room < plan.rooms.size() && room != kGoalRoom;
    });
    return has_end && has_keys &&
           std::ranges::all_of(door_counts, [](std::size_t count) { return count == 1; });
}

// For players who pick up every key.
State enter_room(const Plan& plan, std::size_t room, Keys keys) {
    return {.room = room, .keys = keys | get_keys_in_room(plan, room)};
}

// Finds the shortest walk that ends with a wanted step, for a player who picks
// up every key.
std::vector<Step> find_walk(const Plan& plan, State from,
                            const std::function<bool(Step, State)>& is_wanted) {
    std::vector<Step> arrival_steps(count_states(plan));
    std::vector<std::size_t> previous_states(count_states(plan), kNowhere);
    std::vector<bool> seen(count_states(plan), false);
    std::vector<State> queue = {from};
    seen.at(get_state_index(plan, from)) = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const State state = queue.at(head);
        for (const Step step : find_steps(plan, state)) {
            const State next = enter_room(plan, get_room_after(plan, step), state.keys);
            if (is_wanted(step, next)) {
                std::vector<Step> walk = {step};
                for (std::size_t index = get_state_index(plan, state);
                     previous_states.at(index) != kNowhere; index = previous_states.at(index)) {
                    walk.push_back(arrival_steps.at(index));
                }
                std::ranges::reverse(walk);
                return walk;
            }
            if (!seen.at(get_state_index(plan, next))) {
                seen.at(get_state_index(plan, next)) = true;
                arrival_steps.at(get_state_index(plan, next)) = step;
                previous_states.at(get_state_index(plan, next)) = get_state_index(plan, state);
                queue.push_back(next);
            }
        }
    }
    return {};
}

// For a player who picks up every key.
std::vector<bool> find_reachable_passages(const Plan& plan, State from) {
    std::vector<bool> reachable(plan.passages.size(), false);
    std::vector<bool> seen(count_states(plan), false);
    std::vector<State> queue = {from};
    seen.at(get_state_index(plan, from)) = true;
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const State state = queue.at(head);
        for (const Step step : find_steps(plan, state)) {
            reachable.at(step.passage) = true;
            const State next = enter_room(plan, get_room_after(plan, step), state.keys);
            if (!seen.at(get_state_index(plan, next))) {
                seen.at(get_state_index(plan, next)) = true;
                queue.push_back(next);
            }
        }
    }
    return reachable;
}

std::size_t add_room(Plan& plan) {
    plan.rooms.push_back(RoomKind::Plain);
    return plan.rooms.size() - 1;
}

std::size_t choose(const std::vector<std::size_t>& options, chance::Stream& chance) {
    return options.at(chance.choose_below(static_cast<std::uint32_t>(options.size())));
}

// A drop stays a drop, before or after the new room. The door stays at the
// first room.
bool insert_room(Plan& plan, chance::Stream& chance) {
    const std::size_t index = chance.choose_below(static_cast<std::uint32_t>(plan.passages.size()));
    const Passage passage = plan.passages.at(index);
    const std::size_t room = add_room(plan);
    const bool is_drop_first = passage.kind == PassageKind::Drop && chance.choose_below(2) == 0;
    const bool is_drop_last = passage.kind == PassageKind::Drop && !is_drop_first;
    plan.passages.at(index) = {
        .from = passage.from,
        .to = room,
        .kind = is_drop_first ? PassageKind::Drop : PassageKind::Open,
        .lock = passage.lock,
    };
    plan.passages.push_back({
        .from = room,
        .to = passage.to,
        .kind = is_drop_last ? PassageKind::Drop : PassageKind::Open,
        .lock = kNoLock,
    });
    return true;
}

bool add_side_room(Plan& plan, chance::Stream& chance) {
    std::vector<std::size_t> rooms;
    for (std::size_t room = 0; room < plan.rooms.size(); ++room) {
        if (can_add_passage(plan, room)) {
            rooms.push_back(room);
        }
    }
    if (rooms.empty()) {
        return false;
    }
    const std::size_t from = choose(rooms, chance);
    const std::size_t room = add_room(plan);
    plan.passages.push_back({.from = from, .to = room, .kind = PassageKind::Open, .lock = kNoLock});
    return true;
}

// Replaces a passage with two ways around, each through its own room.
bool add_loop(Plan& plan, chance::Stream& chance, std::size_t max_rooms) {
    std::vector<std::size_t> passages;
    for (std::size_t index = 0; index < plan.passages.size(); ++index) {
        const Passage& passage = plan.passages.at(index);
        if (passage.kind == PassageKind::Open && passage.lock == kNoLock &&
            can_add_passage(plan, passage.from) && can_add_passage(plan, passage.to)) {
            passages.push_back(index);
        }
    }
    if (passages.empty() || plan.rooms.size() + 2 > max_rooms) {
        return false;
    }
    const std::size_t index = choose(passages, chance);
    const Passage passage = plan.passages.at(index);
    const std::size_t first_room = add_room(plan);
    const std::size_t second_room = add_room(plan);
    plan.passages.at(index) = {
        .from = passage.from,
        .to = first_room,
        .kind = PassageKind::Open,
        .lock = kNoLock,
    };
    plan.passages.push_back(
        {.from = first_room, .to = passage.to, .kind = PassageKind::Open, .lock = kNoLock});
    plan.passages.push_back(
        {.from = passage.from, .to = second_room, .kind = PassageKind::Open, .lock = kNoLock});
    plan.passages.push_back(
        {.from = second_room, .to = passage.to, .kind = PassageKind::Open, .lock = kNoLock});
    return true;
}

// Leads back towards the start, so it is never a shortcut to the goal.
bool add_drop(Plan& plan, chance::Stream& chance) {
    const std::vector<std::size_t> moves = count_moves_to_rooms(plan);
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (std::size_t from = 0; from < plan.rooms.size(); ++from) {
        for (std::size_t to = 0; to < plan.rooms.size(); ++to) {
            if (moves.at(to) < moves.at(from) && moves.at(from) != kNowhere &&
                can_add_passage(plan, from) && can_add_passage(plan, to) &&
                !is_connected(plan, from, to)) {
                pairs.emplace_back(from, to);
            }
        }
    }
    if (pairs.empty()) {
        return false;
    }
    const auto [from, to] = pairs.at(chance.choose_below(static_cast<std::uint32_t>(pairs.size())));
    plan.passages.push_back({.from = from, .to = to, .kind = PassageKind::Drop, .lock = kNoLock});
    return true;
}

std::vector<std::size_t> find_reachable_rooms(const Plan& plan) {
    const std::vector<std::size_t> moves = count_moves_to_rooms(plan);
    std::vector<std::size_t> rooms;
    for (std::size_t room = 0; room < plan.rooms.size(); ++room) {
        if (moves.at(room) != kNowhere) {
            rooms.push_back(room);
        }
    }
    return rooms;
}

bool add_lock(Plan& plan, chance::Stream& chance, std::size_t max_rooms) {
    if (plan.keys.size() >= std::min(kMaxLocks, max_rooms / 4)) {
        return false;
    }
    const std::size_t key = plan.keys.size();
    // With its key nowhere, the door stays shut while the passages are tested.
    plan.keys.push_back(kNowhere);
    std::vector<std::size_t> passages;
    std::vector<std::size_t> blocking_passages;
    for (std::size_t index = 0; index < plan.passages.size(); ++index) {
        Passage& passage = plan.passages.at(index);
        if (passage.kind != PassageKind::Open || passage.lock != kNoLock) {
            continue;
        }
        passages.push_back(index);
        passage.lock = key;
        if (count_moves_to_rooms(plan).at(kGoalRoom) == kNowhere) {
            blocking_passages.push_back(index);
        }
        passage.lock = kNoLock;
    }
    if (passages.empty()) {
        plan.keys.pop_back();
        return false;
    }
    const std::size_t door =
        choose(blocking_passages.empty() ? passages : blocking_passages, chance);
    plan.passages.at(door).lock = key;

    std::vector<std::size_t> rooms = find_reachable_rooms(plan);
    std::erase(rooms, kGoalRoom);
    std::vector<std::size_t> rooms_away_from_door = rooms;
    std::erase(rooms_away_from_door, plan.passages.at(door).from);
    std::erase(rooms_away_from_door, plan.passages.at(door).to);
    if (!rooms_away_from_door.empty()) {
        rooms = std::move(rooms_away_from_door);
    }
    std::vector<std::size_t> hosts;
    std::vector<std::size_t> dead_ends;
    for (const std::size_t room : rooms) {
        if (can_add_passage(plan, room)) {
            hosts.push_back(room);
        }
        if (room != kStartRoom && count_passages(plan, room) == 1) {
            dead_ends.push_back(room);
        }
    }
    if (!hosts.empty() && plan.rooms.size() < max_rooms && chance.choose_below(2) == 0) {
        const std::size_t from = choose(hosts, chance);
        const std::size_t room = add_room(plan);
        plan.passages.push_back(
            {.from = from, .to = room, .kind = PassageKind::Open, .lock = kNoLock});
        plan.keys.at(key) = room;
    } else {
        plan.keys.at(key) = choose(dead_ends.empty() ? rooms : dead_ends, chance);
    }
    return true;
}

// Returns false if the rule could not be applied.
bool apply_random_rule(Plan& plan, chance::Stream& chance, std::size_t max_rooms) {
    const std::uint32_t roll = chance.choose_below(10);
    if (roll < 3) {
        return insert_room(plan, chance);
    }
    if (roll < 5) {
        return add_side_room(plan, chance);
    }
    if (roll < 6) {
        return add_loop(plan, chance, max_rooms);
    }
    if (roll < 8) {
        return add_drop(plan, chance);
    }
    return add_lock(plan, chance, max_rooms);
}

} // namespace

std::size_t get_room_before(const Plan& plan, Step step) {
    const Passage& passage = plan.passages.at(step.passage);
    return step.forwards ? passage.from : passage.to;
}

std::size_t get_room_after(const Plan& plan, Step step) {
    const Passage& passage = plan.passages.at(step.passage);
    return step.forwards ? passage.to : passage.from;
}

Plan make_smallest_plan() {
    const Passage passage = {
        .from = kStartRoom,
        .to = kGoalRoom,
        .kind = PassageKind::Open,
        .lock = kNoLock,
    };
    return {.rooms = {RoomKind::Start, RoomKind::Goal}, .passages = {passage}, .keys = {}};
}

Plan generate_plan(std::uint64_t seed, std::size_t max_rooms) {
    Plan plan = make_smallest_plan();
    chance::Stream chance(seed);
    const auto third = static_cast<std::uint32_t>(max_rooms / 3);
    std::uint32_t rules_left = third + chance.choose_below(third + 1);
    // This always ends, because insert_room() always works and keeps the plan
    // solvable.
    while (rules_left > 0 && plan.rooms.size() < max_rooms) {
        Plan candidate = plan;
        if (apply_random_rule(candidate, chance, max_rooms) && is_solvable(candidate) &&
            has_complete_tour(candidate)) {
            plan = std::move(candidate);
            rules_left -= 1;
        }
    }
    return plan;
}

bool is_solvable(const Plan& plan) {
    if (!is_well_formed(plan)) {
        return false;
    }
    const std::vector<std::size_t> moves = count_moves_to_states(plan);
    const std::vector<bool> leads_to_goal = find_states_leading_to_goal(plan);
    return std::ranges::none_of(std::views::zip(moves, leads_to_goal), [](const auto& state) {
        const auto& [count, leads] = state;
        return count != kNowhere && !leads;
    });
}

std::vector<Step> find_tour(const Plan& plan) {
    if (!is_solvable(plan)) {
        return {};
    }
    std::vector<bool> taken_passages(plan.passages.size(), false);
    std::vector<Step> steps;
    State state = enter_room(plan, kStartRoom, 0);
    const auto take_walk = [&](const std::vector<Step>& walk) {
        for (const Step step : walk) {
            taken_passages.at(step.passage) = true;
            steps.push_back(step);
            state = enter_room(plan, get_room_after(plan, step), state.keys);
        }
    };
    const auto is_untaken = [&](Step step) {
        return !taken_passages.at(step.passage) && get_room_after(plan, step) != kGoalRoom;
    };
    // A drop, for example, may make it impossible to return for another
    // passage.
    const auto keeps_all_reachable = [&](Step step, State next) {
        const std::vector<bool> reachable = find_reachable_passages(plan, next);
        for (std::size_t passage = 0; passage < plan.passages.size(); ++passage) {
            if (!taken_passages.at(passage) && passage != step.passage && !reachable.at(passage)) {
                return false;
            }
        }
        return true;
    };
    for (;;) {
        std::vector<Step> walk = find_walk(plan, state, [&](Step step, State next) {
            return is_untaken(step) && keeps_all_reachable(step, next);
        });
        if (walk.empty()) {
            walk =
                find_walk(plan, state, [&](Step step, State /*next*/) { return is_untaken(step); });
        }
        if (walk.empty()) {
            break;
        }
        take_walk(walk);
    }
    take_walk(find_walk(plan, state, [&plan](Step step, State /*next*/) {
        return get_room_after(plan, step) == kGoalRoom;
    }));
    return steps;
}

bool has_complete_tour(const Plan& plan) {
    std::vector<bool> taken_passages(plan.passages.size(), false);
    for (const Step step : find_tour(plan)) {
        taken_passages.at(step.passage) = true;
    }
    return !plan.passages.empty() &&
           std::ranges::all_of(taken_passages, [](bool is_taken) { return is_taken; });
}

} // namespace dungeon
