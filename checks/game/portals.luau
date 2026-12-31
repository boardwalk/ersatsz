-- Whoever falls through a hole in the floor comes out lying in the air, and has to get back on
-- their feet. Until then they can do nothing. It uses the test ground.

local types = require("@check")

local SIGN = "Hole in the floor"
-- From the sign to the middle of the hole, in metres.
local TO_HOLE = vector.create(-2.5, 0, 3)

return function(check: types.Check)
    local ground = check.make_dungeon("testing", 1)
    local world, start = ground.make_world(), ground.start
    local who = world:add_character(start)
    world:step(10)
    for _, sign in world:find_objects("signpost") do
        if sign.values.text == SIGN then
            world:move_character(who, sign.position + TO_HOLE + vector.create(0, 0.5, 0))
        end
    end
    world:step(90)
    local character = world:find_objects("character")[1]
    check.expect(character.values.travels == 1, "a hole in the floor is a portal")
    check.expect(not character.values.tilted, "whoever comes out of it stands up again")
    check.expect(vector.magnitude(character.position - start) < 15, "it leads back to the start")
end
