-- The host may ask for the objects of a dungeon again while they are there. None may be
-- lost or doubled, which would add up over days.

local types = require("@check")

-- The objects that a dungeon's objects make belong to the same making.
local function check_remade(check: types.Check)
    local world = check.make_world({ { low = vector.create(-20, -1, -20), size = vector.create(40, 1, 40) } })
    world:add_character(vector.zero)
    world:add_object("lock", vector.create(8, 0, 0), {
        door_size = vector.create(1, 3, 1),
        into = vector.create(1, 0, 0),
        lock = 0,
        index = 1,
        dungeon = 1,
        making = 5,
    })
    for index, is_carried in { false, true } do
        world:add_object("key_place", vector.create(0, 0, 6 * index), {
            door_offset = vector.create(8, 0, -6 * index),
            is_carried = is_carried,
            lock = 0,
            index = 1 + index,
            dungeon = 1,
            making = 5,
        })
    end
    world:add_object("spawner", vector.create(-10, 0, 0), { makes = "baddie", index = 4, dungeon = 1, making = 5 })
    world:step(4)
    local function count(): number
        world:step(2)
        return #world:find_objects("door") + #world:find_objects("key") + #world:find_objects("baddie")
    end
    check.expect(count() == 5, "a dungeon has a door, two keys and two baddies")
    world:make_dungeon_again(1, 5)
    check.expect(count() == 5, "a dungeon that did not change keeps its doors, keys and baddies")
    world:make_dungeon_again(1, 6)
    check.expect(count() == 0, "a dungeon that changed loses them")
end

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-20, -1, -20), size = vector.create(40, 1, 40) } })
    -- Keeps the place awake.
    world:add_character(vector.zero)
    local function add(dungeon: number, east: number)
        world:add_object("coins", vector.create(east, 0, 0), { amount = 1, index = 1, dungeon = dungeon })
    end
    local function count(): number
        world:step(2)
        return #world:find_objects("coins")
    end
    add(1, 10)
    add(1, 10)
    add(2, 5)
    check.expect(count() == 2, "an object of a dungeon is not made twice in one tick")
    add(1, 10)
    check.expect(count() == 2, "an object of a dungeon is not made again while it is there")
    check_remade(check)
end
