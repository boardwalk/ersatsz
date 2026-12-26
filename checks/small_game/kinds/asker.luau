-- Waits some ticks, sends a message to the host, and is gone.

local types = require("@sim")

type Asker = {
    ask: string,
    asked_site: number,
    seed: number?,
    -- In ticks.
    wait: number,
}

local asker: types.Kind<Asker> = {
    step = function(self, sim)
        if self.wait > 0 then
            self.wait -= 1
            return
        end
        sim:send_to_world(self.ask, { seed = self.seed, site = self.asked_site })
        sim:destroy(self)
    end,
}

return asker
