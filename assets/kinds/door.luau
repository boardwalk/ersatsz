-- A locked or barred door. A character that uses it opens it with a key that was
-- made for it, or without one from its far side, so that nobody is ever shut in. That
-- removes the door and the key, and its lock (lock.luau) makes new ones later.

local types = require("@sim")
local looks = require("./shared/looks")

local BARRED_COLOR = vector.create(0.36, 0.24, 0.14)

type Door = {
    -- Its size in metres.
    box: vector,
    -- The way through it to its far side.
    into: vector,
    -- The number that gives it its colour. Barred doors have none, and no key.
    lock: number?,
    -- The site's number, if it belongs to one.
    site: number?,
}
type Self = types.Self<Door>

local function is_behind(self: Self, sim: types.Sim, who: types.Object): boolean
    return vector.dot(sim:get_offset(self, who) - self.box / 2, self.into) > 0
end

local function is_matching_key(self: Self, object: types.Object): boolean
    return object.kind == "key" and object.opens == self
end

local function find_key(self: Self, sim: types.Sim, who: types.Object): types.Object?
    for _, object in sim:get_held(who) do
        if is_matching_key(self, object) then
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
        if key and is_matching_key(self, key) then
            sim:destroy(key)
            sim:destroy(self)
        end
    end,
    get_look = function(self)
        return looks.make_box(self.box, if self.lock then looks.get_lock_color(self.lock) else BARRED_COLOR)
    end,
}

return door
