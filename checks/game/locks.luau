-- A locked door must never leave anybody stuck: there is always a way to get its keys,
-- and nobody is shut in. That goes wrong too seldom to see it by playing.

local types = require("@check")

local SITE = 1
-- East of the middle. The door is a metre thick, and its far side is to the east.
local DOOR = 5
local BEFORE = 4
local INSIDE = 5.5
local BEHIND = 7
local AWAY = 0
local EAST, WEST = vector.create(1, 0, 0), vector.create(-1, 0, 0)

type Hall = { world: types.World, who: number }

local function get_place(east: number): vector
    return vector.create(east, 0, 0)
end

local function get_key_place(number: number): number
    return -5 - 4 * number
end

-- Each key is true if a baddie carries it.
local function make_hall(check: types.Check, keys: { boolean }): Hall
    local world = check.make_world({ { low = vector.create(-20, -1, -10), size = vector.create(40, 1, 20) } })
    local who = world:add_character(get_place(AWAY))
    world:add_object("lock", get_place(DOOR), {
        door_size = vector.create(1, 3, 1),
        into = EAST,
        site = SITE,
        lock = if #keys > 0 then 0 else nil,
        lock_count = if #keys > 0 then #keys else nil,
    })
    for index, is_carried in keys do
        local at = get_key_place(index - 1)
        world:add_object("key_place", get_place(at), {
            door_offset = get_place(DOOR - at),
            is_carried = is_carried,
            lock = index - 1,
            site = SITE,
        })
    end
    world:step(4)
    return { world = world, who = who }
end

local function skip_minutes(hall: Hall, minutes: number)
    hall.world:skip_seconds(minutes * 60)
    hall.world:step(4)
end

local function move_to(hall: Hall, east: number)
    hall.world:move_character(hall.who, get_place(east))
    hall.world:step(2)
end

-- Uses what is there, facing it.
local function use_from(hall: Hall, east: number, way: vector)
    move_to(hall, east)
    hall.world:push(hall.who, way)
    hall.world:step(1)
    hall.world:push(hall.who, vector.zero)
    hall.world:step(2)
    hall.world:hold(hall.who, { "use" })
    hall.world:step(1)
    hall.world:hold(hall.who, {})
    hall.world:step(4)
end

local function take_key(hall: Hall, number: number)
    use_from(hall, get_key_place(number), EAST)
end

local function count_lying(hall: Hall, kind: string): number
    local count = 0
    for _, object in hall.world:find_objects(kind) do
        if not object.owner then
            count += 1
        end
    end
    return count
end

local function check_one_key(check: types.Check)
    local hall = make_hall(check, { false })
    check.expect(count_lying(hall, "door") == 1 and count_lying(hall, "key") == 1, "a lock has a door and a key")
    take_key(hall, 0)
    check.expect(count_lying(hall, "key") == 0, "a character takes the key")
    skip_minutes(hall, 2)
    check.expect(count_lying(hall, "key") == 1, "another key comes while the door is shut, as the first may be lost")
    use_from(hall, BEFORE, EAST)
    check.expect(count_lying(hall, "door") == 0, "the first key still opens the door")
    move_to(hall, AWAY)
    skip_minutes(hall, 11)
    take_key(hall, 0)
    use_from(hall, BEFORE, EAST)
    check.expect(count_lying(hall, "door") == 0, "a door that came back has a key that opens it")
end

local function check_ways_out(check: types.Check)
    for _, keys in { {}, { false }, { false, false } } :: { { boolean } } do
        local hall = make_hall(check, keys)
        use_from(hall, BEFORE, EAST)
        check.expect(count_lying(hall, "door") == 1, "a door stays shut without its keys")
        use_from(hall, BEHIND, WEST)
        check.expect(count_lying(hall, "door") == 0, "a door opens from its far side without a key")
        move_to(hall, INSIDE)
        skip_minutes(hall, 11)
        check.expect(count_lying(hall, "door") == 0, "a door does not come back on top of somebody")
        move_to(hall, AWAY)
        check.expect(count_lying(hall, "door") == 1, "a door comes back once nobody is in the doorway")
    end
end

local function check_many_keys(check: types.Check)
    local hall = make_hall(check, { false, false })
    take_key(hall, 1)
    use_from(hall, BEFORE, EAST)
    check.expect(count_lying(hall, "door") == 1, "a door with two locks stays shut after one key")
    move_to(hall, AWAY)
    skip_minutes(hall, 5)
    check.expect(count_lying(hall, "key") == 1, "no key comes back for a lock that is open")
    take_key(hall, 0)
    use_from(hall, BEFORE, EAST)
    check.expect(count_lying(hall, "door") == 0, "a door opens after its keys in any order")
end

local function check_lost_carrier(check: types.Check)
    local hall = make_hall(check, { true })
    local world = hall.world
    check.expect(#world:find_objects("baddie") == 1 and count_lying(hall, "key") == 0, "a baddie carries the key")
    -- A pit all around it.
    local below = vector.create(0, -0.5, 0)
    world:add_object("pit", get_place(get_key_place(0)) + below, { size = vector.create(6, 1, 6), site = 2 })
    world:step(10)
    check.expect(#world:find_objects("baddie") == 0, "a pit takes the baddie with the key")
    world:remove_site(2)
    skip_minutes(hall, 2)
    local baddies, keys = world:find_objects("baddie"), world:find_objects("key")
    check.expect(
        #baddies == 1 and #keys == 1 and keys[1].owner == baddies[1].id,
        "another baddie comes with a key after a pit took the first"
    )
end

-- A column that was forgotten makes its objects again, so those that lie further away
-- must go. While their maker may only be asleep, they must stay.
local function check_left_over(check: types.Check)
    for _, kind in { "key", "baddie" } do
        for _, distance in { 2000, 20 } do
            local hall = make_hall(check, {})
            hall.world:add_object(kind, get_place(AWAY), {
                lock = 0,
                made_at = { place = get_place(distance) },
                made_by = { object = 2 ^ 40 },
                walks = true,
            })
            hall.world:step(4)
            check.expect(
                count_lying(hall, kind) == (if distance > 1000 then 1 else 0),
                `a {kind} goes only if its maker is gone, and not if that may be asleep`
            )
        end
    end
end

return function(check: types.Check)
    check_one_key(check)
    check_ways_out(check)
    check_many_keys(check)
    check_lost_carrier(check)
    check_left_over(check)
end
