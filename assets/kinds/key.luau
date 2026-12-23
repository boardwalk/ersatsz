-- A key. A character that uses it picks it up. It is used up on its door.

local types = require("@sim")

type Key = {
    -- The number of its lock, within its site.
    lock: number,
    -- The site's number, if it belongs to one.
    site: number?,
}

local key: types.Kind<Key> = {
    used = function(self, sim, who)
        if self.owner == nil then
            sim:give(self, who)
        end
    end,
}

return key
