-- The host may ask for the objects of a site again while they are there. None may be
-- lost or doubled, which would add up over days.

local types = require("@check")

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-20, -1, -20), size = vector.create(40, 1, 40) } })
    -- Keeps the place awake.
    world:add_character(vector.zero)
    local function add(site: number, east: number)
        world:add_object("coins", vector.create(east, 0, 0), { amount = 1, index = 1, site = site })
    end
    local function count(): number
        world:step(2)
        return #world:find_objects("coins")
    end
    add(1, 10)
    add(1, 10)
    add(2, 5)
    check.expect(count() == 2, "an object of a site is not made twice in one tick")
    add(1, 10)
    check.expect(count() == 2, "an object of a site is not made again while it is there")
    world:remove_site(1)
    add(1, 12)
    check.expect(count() == 2, "a site made again has its new objects instead of the old ones")
    world:remove_site(1)
    check.expect(count() == 1, "removing a site removes exactly its own objects")
end
