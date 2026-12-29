-- Makes a key for a door, and another one some time after someone takes it. The key
-- lies here, or a baddie that stands here carries it. Only a marker shows where the
-- key place is.

local types = require("@sim")
local health = require("@game/kinds/shared/health")
local made = require("@game/kinds/shared/made")

type KeyPlace = {
    -- The number of the key, which gives it its colour.
    lock: number,
    -- From here to the door's corner, in metres.
    door_offset: vector,
    -- True if a baddie has the key.
    is_carried: boolean?,
    -- True in a level for a bot, which cannot fight. Then the key lies here.
    for_bot: boolean?,
    -- The dungeon that it belongs to, if any.
    dungeon: types.Object?,
    -- The making of that dungeon.
    making: number?,
    -- The door that the last key was made for, that key, and the baddie that has it.
    door: types.Object?,
    key: types.Object?,
    carrier: types.Object?,
    -- The world time of the next key, while there is none.
    due: number?,
}
type Self = types.Self<KeyPlace>

local WAIT = 60 -- seconds of world time

local function is_carried(self: Self): boolean
    return self.is_carried == true and not self.for_bot
end

local function find_door(self: Self, sim: types.Sim): types.Object?
    local last = self.door
    if last and last.kind ~= nil then
        return last
    end
    for _, other in sim:find_near(self, vector.magnitude(self.door_offset) + 1) do
        if other.kind == "door" and vector.magnitude(sim:get_offset(self, other) - self.door_offset) < 0.1 then
            return other
        end
    end
    return nil
end

-- Returns true if the last key is still where it was made.
local function is_key_there(self: Self, sim: types.Sim): boolean
    local key = self.key
    if not key or key.kind == nil then
        return false
    end
    if is_carried(self) then
        return key.owner ~= nil and key.owner == self.carrier
    end
    return key.owner == nil and vector.magnitude(sim:get_offset(self, key)) < 0.1
end

local function make_key(self: Self, sim: types.Sim, position: types.Position, door: types.Object)
    local holder: types.Object?
    if is_carried(self) then
        holder = self.carrier
        if not holder or holder.kind == nil or health.is_dead(holder) then
            holder = sim:make("baddie", position, {
                walks = true,
                home = position,
                dungeon = self.dungeon,
                making = self.making,
                key_lock = self.lock,
                made_by = self,
                made_at = position,
            })
        end
        self.carrier = holder
    end
    self.key = sim:make("key", holder or position, {
        lock = self.lock,
        opens = door,
        made_by = self,
        made_at = position,
        dungeon = self.dungeon,
        making = self.making,
    })
    self.door = door
    self.due = nil
end

local key_place: types.Kind<KeyPlace> = {
    step = function(self, sim)
        local position = sim:get_position(self)
        local door = find_door(self, sim)
        -- Without a door in reach, it may only be asleep.
        if not position or not door or door.lock ~= self.lock then
            return
        end
        local is_there = is_key_there(self, sim)
        local is_new_door = door ~= self.door
        if is_there and not is_new_door then
            if self.due then
                self.due = nil
            end
            return
        end
        local now = sim:get_world_time()
        if not is_new_door and self.due and now < self.due then
            return
        end
        -- With nobody near, the baddie with the key could be asleep, which looks the same
        -- from here as being gone.
        if is_carried(self) and not made.is_character_near(self, sim) then
            return
        end
        if is_new_door then
            -- The old key does not open the new door.
            if is_there and self.key then
                sim:destroy(self.key)
            end
            make_key(self, sim, position, door)
        elseif not self.due then
            self.due = now + WAIT
        else
            make_key(self, sim, position, door)
        end
    end,
}

return key_place
