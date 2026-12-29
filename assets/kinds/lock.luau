-- Looks after a locked door, and brings it back some time after someone opens it. Its
-- key comes from a key place (key_place.luau). A barred door has no key, and only
-- opens from its far side. Only a marker shows where the lock is.

local types = require("@sim")
local made = require("@game/kinds/shared/made")

type Lock = made.Waiting & {
    -- The number of the door's key. Barred doors have none.
    lock: number?,
    -- In metres. The door's corner is at the lock. This is not named `box`, which
    -- would make the lock itself solid.
    door_size: vector,
    -- The way through the door to its far side, where it opens without a key.
    into: vector,
    -- The dungeon that it belongs to, if any.
    dungeon: types.Object?,
    -- The making of that dungeon.
    making: number?,
    -- The last one that it made.
    door: types.Object?,
}
type Self = types.Self<Lock>

local DOOR_WAIT = 600 -- seconds of world time
-- A door does not come back with someone this near it, in metres.
local DOORWAY = 1

local function is_doorway_clear(self: Self, sim: types.Sim): boolean
    for _, other in sim:find_near(self, vector.magnitude(self.door_size) + DOORWAY) do
        if other.kind == "character" or other.walks then
            local offset = sim:get_offset(self, other)
            local nearest = vector.clamp(offset, vector.zero, self.door_size)
            if vector.magnitude(offset - nearest) < DOORWAY then
                return false
            end
        end
    end
    return true
end

local function make_door(self: Self, sim: types.Sim, position: types.Position)
    self.door = sim:make("door", position, {
        box = self.door_size,
        into = self.into,
        lock = self.lock,
        dungeon = self.dungeon,
        making = self.making,
    })
    self.due = nil
end

local lock: types.Kind<Lock> = {
    step = function(self, sim)
        local position = sim:get_position(self)
        if not position then
            return
        end
        local door = self.door
        if not door or made.is_next_due(self, sim, door.kind ~= nil, DOOR_WAIT) and is_doorway_clear(self, sim) then
            make_door(self, sim, position)
        end
    end,
}

return lock
