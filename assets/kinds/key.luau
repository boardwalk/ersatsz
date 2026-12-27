-- A key. A character that uses it picks it up. It opens only the door that it was
-- made for, not one that replaces it, and is used up by that.

local types = require("@sim")
local looks = require("@game/kinds/shared/looks")
local made = require("@game/kinds/shared/made")

type Key = made.Made & {
    -- The number that gives it its colour, the same as its door's.
    lock: number,
    -- The door that it was made for.
    opens: types.Object?,
    -- The dungeon that it belongs to, if any.
    dungeon: types.Object?,
    decays_at: number?,
}

local SIZE = vector.create(0.4, 0.4, 0.4)
local HEIGHT = vector.create(0, 0.8, 0)

local key: types.Kind<Key> = {
    step = function(self, sim)
        -- One that a player put down goes by itself.
        if not self.decays_at and made.is_left_over(self, sim) then
            sim:destroy(self)
        end
    end,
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
