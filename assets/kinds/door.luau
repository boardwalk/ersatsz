-- A locked or barred door. A character that uses it opens it with the key that was
-- made for it, or without one from its far side, so that nobody is ever shut in. The
-- open door is gone, and its lock (lock.luau) makes a new one later.

local types = require("@sim")
local bodies = require("@game/kinds/shared/bodies")
local looks = require("@game/kinds/shared/looks")

local BARRED_COLOR = vector.create(0.36, 0.24, 0.14)

type Door = {
    -- Its size in metres.
    size: vector,
    -- The way through it to its far side, in its own directions.
    into: vector,
    -- The number of its key, which gives it its colour. Barred doors have none.
    lock: number?,
    -- The dungeon that it belongs to, if any.
    dungeon: types.Object?,
}
type Self = types.Self<Door>

local function is_behind(self: Self, sim: types.Sim, who: types.Object): boolean
    local offset = sim:rotate_back(sim:get_orientation(self), sim:get_offset(self, who))
    return vector.dot(offset - self.size / 2, self.into) > 0
end

local function find_key(self: Self, sim: types.Sim, who: types.Object): types.Object?
    for _, object in sim:get_held(who) do
        if object.kind == "key" and object.opens == self then
            return object
        end
    end
    return nil
end

local door: types.Kind<Door> = {
    use = function(self, sim, who, with)
        if is_behind(self, sim, who) then
            sim:destroy(self)
            return
        end
        local key = with or find_key(self, sim, who)
        if key and key.kind == "key" and key.opens == self then
            sim:destroy(key)
            sim:destroy(self)
        end
    end,
    get_body = function(self)
        return bodies.make_box(self.size)
    end,
    get_look = function(self)
        return looks.make_box(self.size, if self.lock then looks.get_lock_color(self.lock) else BARRED_COLOR)
    end,
}

return door
