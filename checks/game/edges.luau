-- Baddies must not walk off a high edge. They did in 1 of 20 dungeons that had some,
-- which is too seldom to see it by playing.

local types = require("@check")

local EDGE = 10
local SECONDS = 20

-- Moves the character about over the edge, and returns true if the baddie never falls.
local function is_safe_at_edge(world: types.World, middle: vector, swing: number): boolean
    local who = world:add_character(middle)
    world:add_object("baddie", vector.create(EDGE - 3, 0, 0), { walks = true })
    world:step(4)
    for tick = 1, SECONDS * 60 do
        -- From -1 to 1 and back, every 12 seconds.
        local turn = math.abs(tick / 180 % 4 - 2) - 1
        world:move_character(who, middle + vector.create(0, 0, swing * turn))
        world:step(1)
        local baddie = world:find_objects("baddie")[1]
        if not baddie or baddie.position.y < -0.5 then
            return false
        end
    end
    return true
end

return function(check: types.Check)
    local floor = { low = vector.create(-20, -1, -15), size = vector.create(20 + EDGE, 1, 30) }
    check.expect(
        is_safe_at_edge(check.make_world({ floor }), vector.create(EDGE + 5, 0, 0), 4),
        "a baddie stays off an edge while the character beyond it moves about"
    )
    -- The wall goes on past the edge, and is low enough to see over.
    local walled = check.make_world({ floor })
    walled:add_object("door", vector.create(EDGE - 6, 0, 0.5), { box = vector.create(10, 0.8, 1) })
    check.expect(
        is_safe_at_edge(walled, vector.create(EDGE + 4, 0, 8), 0),
        "a baddie does not slide along a wall and over an edge"
    )
end
