-- A key. A character that uses it picks it up. It is used up on its door.

local types = require("@sim")
local looks = require("./shared/looks")

type Key = {
    -- The number of its lock, within its site.
    lock: number,
    -- The site's number, if it belongs to one.
    site: number?,
}

local SIZE = vector.create(0.4, 0.4, 0.4)
local HEIGHT = vector.create(0, 0.8, 0)

local key: types.Kind<Key> = {
    use = function(self, sim, who)
        if self.owner == nil then
            sim:give(self, who)
        end
    end,
    get_look = function(self)
        return { { shape = "box", size = SIZE, middle = HEIGHT, color = looks.get_lock_color(self.lock) } }
    end,
}

return key
