-- A trap on a ramp lets a boulder go when someone is there, and is ready again later. If it
-- did not wait, or its boulders stayed, a dungeon would fill up with them.

local types = require("@check")

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-20, -1, -20), size = vector.create(60, 1, 40) } })
    local who = world:add_character(vector.create(-10, 0, 0))
    world:add_object("boulder_trap", vector.create(0, 4, 0), { ramp = vector.create(8, 4, 3) })
    local function count(): number
        return #world:find_objects("boulder")
    end
    world:step(60)
    check.expect(count() == 0, "a trap waits until someone is on its ramp")
    -- The ground is where the ramp ends.
    world:move_character(who, vector.create(8, 0, 0))
    world:step(120)
    check.expect(count() == 1, "it lets one boulder go")
    world:step(700)
    check.expect(count() == 0, "a boulder goes away")
    world:move_character(who, vector.create(8, 0, 0))
    world:skip_seconds(60)
    world:step(4)
    check.expect(count() == 1, "the trap is ready again some time later")
end
