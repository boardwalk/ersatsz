-- Two players who use the same thing in the same tick must not both get what is in it.
-- That is too rare to see it by playing.

local types = require("@check")

local function count_coins(world: types.World): number
    local count = 0
    for _, coins in world:find_objects("coins") do
        count += coins.values.amount
    end
    return count
end

-- Two characters stand by the object and use it at once.
local function use_together(check: types.Check, kind: string, values: { [string]: any }): types.World
    local world = check.make_world({ { low = vector.create(-10, -1, -10), size = vector.create(20, 1, 20) } })
    world:add_object(kind, vector.zero, values)
    local characters = {}
    for _, south in { -1, 1 } do
        table.insert(characters, world:add_character(vector.create(-1, 0, south)))
    end
    world:step(4)
    for _, who in characters do
        world:hold(who, { "use" })
    end
    world:step(4)
    return world
end

return function(check: types.Check)
    local by_body = use_together(check, "baddie", { walks = true, health = 0 })
    check.expect(count_coins(by_body) == 1, "a body gives its coins to one of two characters")
    local by_chest = use_together(check, "chest", { box = vector.create(1, 0.75, 1) })
    check.expect(count_coins(by_chest) == 20, "a chest gives its coins to one of two characters")
end
