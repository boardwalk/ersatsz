-- Looks after a locked door and its key. It makes both, and brings back the key
-- some time after someone takes it, and the door some time after someone opens
-- it. Only a marker shows where the lock is.

local types = require("@sim")

type Lock = {
    -- The number that gives the door and the key their colour.
    lock: number,
    -- In metres. The door's corner is at the lock. This is not named `box`, which
    -- would make the lock itself solid.
    door_size: vector,
    -- The way through the door to its far side, where it opens without a key.
    into: vector,
    -- From the lock to the key's place, in metres.
    key_offset: vector,
    -- The site that it belongs to, if any.
    site: number?,
    -- The last ones that it made.
    door: types.Object?,
    key: types.Object?,
    -- The world time when each comes back, while it is gone.
    door_due: number?,
    key_due: number?,
}
type Self = types.Self<Lock>

local DOOR_WAIT = 600 -- seconds of world time
local KEY_WAIT = 60
-- Everything this near a character is awake, in metres. Further away, an object
-- may be asleep, which looks the same from here as being gone.
local AWAKE = 250
-- A door does not come back with someone this near it, in metres.
local DOORWAY = 1

-- Returns true if the key's place can be seen from here as it is.
local function is_key_awake(self: Self, sim: types.Sim): boolean
    for _, other in sim:find_near(self, AWAKE) do
        if
            other.kind == "character"
            and vector.magnitude(sim:get_offset(self, other) - self.key_offset) < AWAKE
        then
            return true
        end
    end
    return false
end

local function is_key_in_place(self: Self, sim: types.Sim): boolean
    local key = self.key
    return key ~= nil
        and key.kind ~= nil
        and key.owner == nil
        and vector.magnitude(sim:get_offset(self, key) - self.key_offset) < 0.1
end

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

local function make_key(self: Self, sim: types.Sim, place: types.Place, door: types.Object?)
    self.key = sim:make("key", sim:add_offset(place, self.key_offset), {
        lock = self.lock,
        opens = door,
        site = self.site,
    })
    self.key_due = nil
end

-- Brings the key back while the door is locked. The one that was taken still
-- opens the door too.
local function step_key(self: Self, sim: types.Sim, place: types.Place)
    if is_key_in_place(self, sim) then
        if self.key_due then
            self.key_due = nil
        end
        return
    end
    local now = sim:get_world_time()
    if self.key_due and now < self.key_due or not is_key_awake(self, sim) then
        return
    end
    if self.key_due then
        make_key(self, sim, place, self.door)
    else
        self.key_due = now + KEY_WAIT
    end
end

-- Makes the door and a new key for it.
local function make_door(self: Self, sim: types.Sim, place: types.Place)
    -- The key that lies there does not open the new door.
    if self.key and is_key_in_place(self, sim) then
        sim:destroy(self.key)
    end
    self.door = sim:make("door", place, {
        box = self.door_size,
        into = self.into,
        lock = self.lock,
        site = self.site,
    })
    self.door_due = nil
    make_key(self, sim, place, self.door)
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
            step_key(self, sim, place)
        elseif not self.door_due then
            self.door_due = sim:get_world_time() + DOOR_WAIT
        elseif
            sim:get_world_time() >= self.door_due
            and is_doorway_clear(self, sim)
            and is_key_awake(self, sim)
        then
            make_door(self, sim, place)
        end
    end,
}

return lock
