-- The things that have to be done to get out of a dungeon, whatever its rooms are
-- like: one key or several for the last door, some of them carried by baddies.

local types = require("@dungeon")

local goals = {}

-- The most keys that a door can need. Each has its own colour.
goals.MAX_KEYS = 3

-- Returns true for each key that a baddie carries, and false for each that lies
-- somewhere.
function goals.choose_keys(chance: types.Chance): { boolean }
    local roll = chance:choose_below(100)
    if roll < 25 then
        return { false }
    elseif roll < 50 then
        return { true }
    end
    local keys = {}
    local has_carried = chance:choose_below(100) < 50
    for index = 1, 2 + chance:choose_below(goals.MAX_KEYS - 1) do
        keys[index] = has_carried and index == 1
    end
    return keys
end

-- Returns true if a baddie carries a key that would otherwise lie in a room.
function goals.is_carried(chance: types.Chance): boolean
    return chance:choose_below(100) < 30
end

return goals
