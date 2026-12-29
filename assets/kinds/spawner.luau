-- Makes a baddie, or another walking object, and a new one some time after it
-- dies. Only a marker shows where the spawner is.

local types = require("@sim")
local health = require("@game/kinds/shared/health")
local made = require("@game/kinds/shared/made")

type Spawner = made.Waiting & {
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
}

local WAIT = 300 -- seconds of world time

local spawner: types.Kind<Spawner> = {
    step = function(self, sim)
        if self.for_bot then
            return
        end
        local last = self.made
        local position = sim:get_position(self)
        if not position then
            return
        end
        if last then
            local is_alive = last.kind ~= nil and not health.is_dead(last)
            if not made.is_next_due(self, sim, is_alive, WAIT) then
                return
            end
        elseif not made.is_character_near(self, sim) then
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
