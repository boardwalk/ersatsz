-- Makes a baddie, or another walking object, and a new one some time after it
-- dies. Only a marker shows where the spawner is.

local types = require("@sim")
local health = require("@game/kinds/shared/health")

type Spawner = {
    -- The kind that it makes.
    makes: string,
    -- The site that it belongs to. Its baddies go when the site does.
    site: number?,
    -- True in a level for a bot, which cannot fight. Then it makes none.
    for_bot: boolean?,
    -- The last one that it made.
    made: types.Object?,
    -- The world time of the next one, once the last is dead or gone.
    due: number?,
}

local WAIT = 300 -- seconds of world time
-- It only looks while a character is this near, in metres. Further away, the last
-- one could be asleep, which looks the same from here as being gone.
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
        if self.for_bot then
            return
        end
        local made = self.made
        if made and made.kind ~= nil and not health.is_dead(made) then
            if self.due then
                self.due = nil
            end
            return
        end
        local place = sim:get_place(self)
        if not place or not is_character_near(self, sim) then
            return
        end
        if made and not self.due then
            self.due = sim:get_world_time() + WAIT
        end
        if self.due and sim:get_world_time() < self.due then
            return
        end
        self.made = sim:make(self.makes, place, {
            walks = true,
            home = place,
            site = self.site,
            made_by = self,
            made_at = place,
        })
        self.due = nil
    end,
}

return spawner
