-- Looks after a locked door, and brings it back some time after someone opens it. Its
-- keys come from key places (key_place.luau). A barred door has no key, and only
-- opens from its far side. Only a marker shows where the lock is.

local types = require("@sim")

type Lock = {
    -- The number of the door's first key, and how many keys it needs, with the
    -- numbers after that. Both are missing if the door is barred.
    lock: number?,
    lock_count: number?,
    -- In metres. The door's corner is at the lock. This is not named `box`, which
    -- would make the lock itself solid.
    door_size: vector,
    -- The way through the door to its far side, where it opens without a key.
    into: vector,
    -- The site that it belongs to, if any.
    site: number?,
    -- The last one that it made.
    door: types.Object?,
    -- The world time when it comes back, while it is gone.
    door_due: number?,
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

local function make_door(self: Self, sim: types.Sim, place: types.Place)
    self.door = sim:make("door", place, {
        box = self.door_size,
        into = self.into,
        lock = self.lock,
        lock_count = self.lock_count,
        site = self.site,
    })
    self.door_due = nil
end

local lock: types.Kind<Lock> = {
    step = function(self, sim)
        local place = sim:get_place(self)
        if not place then
            return
        end
        local door = self.door
        if not door then
            make_door(self, sim, place)
        elseif door.kind ~= nil then
            return
        elseif not self.door_due then
            self.door_due = sim:get_world_time() + DOOR_WAIT
        elseif sim:get_world_time() >= self.door_due and is_doorway_clear(self, sim) then
            make_door(self, sim, place)
        end
    end,
}

return lock
