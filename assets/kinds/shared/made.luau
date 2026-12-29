-- For objects that another one makes, and makes again when they are gone, such
-- as a lock's key or a spawner's baddie.
--
-- The host forgets places that nobody was near for a while, and each on its own.
-- So a maker may be forgotten and come back while what it made is still there.

local types = require("@sim")

local made = {}

export type Made = {
    -- Its maker, and the maker's position.
    made_by: types.Object?,
    made_at: types.Position?,
}

-- Everything this near a character is awake, in metres. Further away, an object
-- may be asleep, which looks the same from here as being gone.
local AWAKE = 250

-- Returns true if everything at an offset from the object is awake.
function made.is_awake(self: types.Handle, sim: types.Sim, offset: vector): boolean
    for _, other in sim:find_near(self, AWAKE) do
        if other.kind == "character" and vector.magnitude(sim:get_offset(self, other) - offset) < AWAKE then
            return true
        end
    end
    return false
end

-- It is safe to say that something is gone while a character is this near its maker, in
-- metres. Baddies go up to 60 m away.
local NEAR = 100

function made.is_character_near(self: types.Handle, sim: types.Sim): boolean
    for _, other in sim:find_near(self, NEAR) do
        if other.kind == "character" then
            return true
        end
    end
    return false
end

-- The values that `is_next_due` keeps on a maker.
export type Waiting = {
    -- The world time of the next one, while there is none.
    due: number?,
}

-- Returns true when a maker should make the next one, this many seconds of world time after
-- the last one went. Call it every turn, and clear `due` once the next one is made.
function made.is_next_due(self: types.Self<Waiting>, sim: types.Sim, is_there: boolean, seconds: number): boolean
    if is_there then
        if self.due then
            self.due = nil
        end
        return false
    end
    -- The time comes first, because looking around takes far longer.
    local now = sim:get_world_time()
    if self.due and now < self.due then
        return false
    end
    -- With nobody near, the last one could be asleep.
    if not made.is_character_near(self, sim) then
        return false
    end
    if not self.due then
        self.due = now + seconds
        return false
    end
    return true
end

-- Returns true if its maker is gone, so that a new maker makes another one.
function made.is_left_over(self: types.Self<Made>, sim: types.Sim): boolean
    local maker, position = self.made_by, sim:get_position(self)
    if not maker or maker.kind ~= nil or not self.made_at or not position then
        return false
    end
    return made.is_awake(self, sim, sim:get_position_offset(position, self.made_at))
end

return made
