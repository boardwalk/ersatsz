-- Adds doors with their locks and keys to a level, for every kind of dungeon.

local lattice = require("./lattice")
local types = require("@dungeon")

local locks = {}

export type Key = {
    -- The place in cells, where it lies or its baddie stands.
    at: vector,
    is_carried: boolean,
}

-- Adds a door that needs all of the keys, in any order. `first` is the number of the
-- first one, from 0. Without keys the door is barred.
function locks.add(level: types.Level, door: types.Box, into: vector, first: number, keys: { Key })
    local values: { [string]: boolean | number | string | vector } = {
        door_size = door.size * lattice.CELL_METRES,
        into = into,
    }
    if #keys > 0 then
        values.lock = first
        values.lock_count = #keys
    end
    table.insert(level.objects, { kind = "lock", at = door.low, values = values })
    for index, key in keys do
        table.insert(level.objects, {
            kind = "key_place",
            at = key.at,
            values = {
                lock = first + index - 1,
                door_offset = (door.low - key.at) * lattice.CELL_METRES,
                is_carried = key.is_carried,
            },
        })
    end
end

return locks
