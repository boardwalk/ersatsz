-- Nothing that a player can send may make a script fail, because that stops the game.
-- Two players send at random whatever they can, with some of everything around them.

local types = require("@check")

local TICKS = 6000
local REFILL = 300 -- ticks

-- Simple random numbers (Park and Miller's method).
type Chance = { state: number }
local function choose_below(chance: Chance, count: number): number
    chance.state = chance.state * 48271 % 2147483647
    return chance.state // 7 % count
end

-- Each part is from -1 to 1.
local function choose_vector(chance: Chance): vector
    local function choose_part(): number
        return choose_below(chance, 2001) / 1000 - 1
    end
    return vector.create(choose_part(), choose_part(), choose_part())
end

local OBJECTS: { { kind: string, values: { [string]: any } } } = {
    { kind = "baddie", values = { walks = true } },
    { kind = "bind_point", values = { box = vector.create(0.5, 1.25, 0.5) } },
    { kind = "chest", values = { box = vector.create(1, 0.75, 1) } },
    { kind = "coins", values = { amount = 3 } },
    { kind = "key", values = { lock = 1 } },
    { kind = "key_place", values = { lock = 1, door_offset = vector.create(2, 0, 0) } },
    {
        kind = "lock",
        values = {
            lock = 1,
            door_size = vector.create(1, 3, 1),
            into = vector.create(1, 0, 0),
        },
    },
    { kind = "spawner", values = { makes = "baddie" } },
}

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-10, -1, -10), size = vector.create(20, 1, 20) } })
    local characters = { world:add_character(vector.zero), world:add_character(vector.create(1, 0, 0)) }
    -- Objects of one kind, which changes now and then, and an id that nothing has.
    local ids = { 987654321 }
    local accepted = 0
    local chance: Chance = { state = 7919 }
    for tick = 0, TICKS - 1 do
        if tick % REFILL == 0 then
            for index, object in OBJECTS do
                local position = choose_vector(chance) * 4
                local values = table.clone(object.values)
                values.dungeon, values.index = 1, index
                world:add_object(object.kind, vector.create(position.x, 0, position.z), values)
            end
        end
        if tick % 10 == 0 then
            ids = { 987654321 }
            for _, object in world:find_objects(OBJECTS[choose_below(chance, #OBJECTS) + 1].kind) do
                table.insert(ids, object.id)
            end
        end
        for _, who in characters do
            for _, name in check.control_names do
                local value = if choose_below(chance, 3) == 0 then choose_vector(chance) else vector.zero
                world:set_control(who, name, value)
            end
            for _, name in { "use", "drop" } do
                local object = ids[choose_below(chance, #ids) + 1]
                if choose_below(chance, 4) == 0 and world:ask(who, name, { object = { object = object } }) then
                    accepted += 1
                end
            end
        end
        world:step(1)
    end
    check.expect(accepted > TICKS / 2, "characters accept requests")
end
