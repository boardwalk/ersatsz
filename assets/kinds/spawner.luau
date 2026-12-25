-- Makes a baddie, or another walking object, and a new one some time after it is
-- gone. Only a marker shows where the spawner is.

local types = require("@sim")

type Spawner = {
    -- The kind that it makes.
    makes: string,
    -- The site that it belongs to. Its baddies go when the site does.
    site: number?,
    -- The last one that it made.
    made: types.Object?,
    -- Ticks until the next one, once the last is gone.
    wait: number?,
}

local WAIT = 18000 -- ticks: 5 minutes
-- Time only passes while a character is this near, in metres. Further away, what
-- it made could be asleep, which looks the same from here as being gone.
local NEAR = 100

local function is_character_near(self: types.Self<Spawner>, sim: types.Sim): boolean
    for _, other in sim:find_near(self, NEAR) do
        if other.kind == "character" then
            return true
        end
    end
    return false
end

local spawner: types.Kind<Spawner> = {
    step = function(self, sim)
        local made = self.made
        if made and made.kind ~= nil then
            if self.wait then
                self.wait = nil
            end
            return
        end
        local place = sim:get_place(self)
        if not place or not is_character_near(self, sim) then
            return
        end
        local wait = if made then (self.wait or WAIT) - 1 else 0
        if wait > 0 then
            self.wait = wait
            return
        end
        self.made = sim:make(self.makes, place, { walks = true, home = place, site = self.site })
        self.wait = nil
    end,
}

return spawner
