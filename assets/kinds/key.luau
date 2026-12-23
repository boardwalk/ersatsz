-- A key: it lies where it was put until a character uses it, and is that
-- character's from then on, until it is used up on its door.

local types = require("@sim")

type Key = {
    -- Which lock it is the key of, of those of its site.
    lock: number,
    -- The site's number, if it is of one.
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
