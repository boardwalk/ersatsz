-- Every dungeon can be finished, with all its keys and doors, and nobody gets round a
-- locked door or up a drop. A bot walks through some of each kind.

local types = require("@check")

local MINUTES = 10

local SETS: { { kind: string, seeds: number } } = {
    { kind = "random", seeds = 16 },
    { kind = "crypt", seeds = 2 },
}

-- Returns true if a bot can go the way, without falling out of the world.
local function can_go(dungeon: types.Dungeon, way: types.Way): boolean
    local world = dungeon.make_world()
    return world:walk(world:add_character(way.from), { way.from, way.to }, 10)
end

local function check_walked(check: types.Check, dungeon: types.Dungeon, name: string)
    local world = dungeon.make_world()
    local who = world:add_character(dungeon.start)
    local is_done = world:walk(who, dungeon.circuit, MINUTES * 60)
    world:step(60)
    local values = world:find_objects("character")[1].values
    check.expect(
        is_done and values.travels == 1 and not values.tilted and not values.falls and #world:find_objects("door") == 0,
        `{name} can be finished, through every door and the way out, on its feet`
    )
    for _, drop in dungeon.drops do
        check.expect(not can_go(dungeon, drop), `{name} has a drop that nobody can climb`)
    end
    for _, door in dungeon.doors do
        check.expect(not can_go(dungeon, door), `{name} has a door that is shut without its keys`)
        local back = { from = door.to, to = door.from }
        check.expect(can_go(dungeon, back), `{name} has a door that opens from behind`)
    end
end

return function(check: types.Check)
    for _, set in SETS do
        for seed = 1, set.seeds do
            local name = `{set.kind}:{seed}`
            check_walked(check, check.make_dungeon(set.kind, seed), name)
        end
    end
    for index, sample in check.make_room_samples() do
        local world = sample.make_world()
        local is_done = world:walk(world:add_character(sample.start), sample.circuit, MINUTES * 60)
        check.expect(is_done, `every path of room design {index} can be walked`)
    end
end
