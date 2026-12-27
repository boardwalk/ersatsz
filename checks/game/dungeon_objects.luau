-- The host may ask for the objects of a dungeon again while they are there. None may be
-- lost or doubled, which would add up over days.

local types = require("@check")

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
end
