-- A character remembers the dungeons that it has been to. The planner goes by that, and
-- without it nobody would be given anything more to do.

local types = require("@check")

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-20, -1, -20), size = vector.create(60, 1, 40) } })
    -- Only the west end of the floor is inside the dungeon.
    local inside, outside = vector.create(-10, 0, 0), vector.create(10, 0, 0)
    world:add_object("dungeon", vector.zero, {
        plan = "random",
        seed = 1,
        claim = vector.create(10, 0, 10),
        inside_from = vector.create(-20, -1, -20),
        inside_size = vector.create(20, 5, 40),
    })
    local who = world:add_character(outside)
    local function go(position: vector): any
        world:move_character(who, position)
        world:step(60)
        return world:find_objects("character")[1].values.dungeons_entered
    end
    check.expect(go(outside) == nil, "walking past a dungeon is no visit")
    local dungeon = tostring(world:find_objects("dungeon")[1].id)
    check.expect(go(inside) == dungeon, "a character remembers a dungeon that it goes into")
    go(outside)
    check.expect(go(inside) == dungeon, "the same dungeon is only remembered once")
end
