-- Makes a baddie, or another walking object, and a new one some time after it
-- dies. Only a marker shows where the spawner is.

local types = require("@sim")
local health = require("@game/kinds/shared/health")
local made = require("@game/kinds/shared/made")

type Spawner = {
    -- The kind that it makes.
    makes: string,
    -- The dungeon that it belongs to, if any.
    dungeon: types.Object?,
    -- The making of that dungeon.
    making: number?,
    -- True in a level for a bot, which cannot fight. Then it makes none.
    for_bot: boolean?,
    -- The last one that it made.
    made: types.Object?,
    -- The world time of the next one, once the last is dead or gone.
    due: number?,
}

local WAIT = 300 -- seconds of world time

local spawner: types.Kind<Spawner> = {
    step = function(self, sim)
        if self.for_bot then
            return
        end
        local last = self.made
        if last and last.kind ~= nil and not health.is_dead(last) then
            if self.due then
                self.due = nil
            end
            return
        end
        local now = sim:get_world_time()
        if self.due and now < self.due then
            return
        end
        -- With nobody near, the last one could be asleep, which looks the same from here as
        -- being gone.
        local position = sim:get_position(self)
        if not position or not made.is_character_near(self, sim) then
            return
        end
        if last and not self.due then
            self.due = now + WAIT
            return
        end
        self.made = sim:make(self.makes, position, {
            walks = true,
            home = position,
            dungeon = self.dungeon,
            making = self.making,
            made_by = self,
            made_at = position,
        })
        self.due = nil
    end,
}

return spawner
