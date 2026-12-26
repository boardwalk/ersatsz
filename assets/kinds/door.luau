-- A locked or barred door. A character that uses it opens its locks with the keys that
-- were made for it. From its far side it opens without any, so that nobody is ever
-- shut in. The open door is gone, and its lock (lock.luau) makes a new one later.

local types = require("@sim")
local door_locks = require("./shared/door_locks")
local looks = require("./shared/looks")

local BARRED_COLOR = vector.create(0.36, 0.24, 0.14)
local OPEN_COLOR = vector.create(0.22, 0.22, 0.23)

type Door = door_locks.Locked & {
    -- Its size in metres.
    box: vector,
    -- The way through it to its far side.
    into: vector,
    -- The site's number, if it belongs to one.
    site: number?,
}
type Self = types.Self<Door>

local function is_behind(self: Self, sim: types.Sim, who: types.Object): boolean
    return vector.dot(sim:get_offset(self, who) - self.box / 2, self.into) > 0
end

local function is_matching_key(self: Self, object: types.Object): boolean
    return object.kind == "key" and object.opens == self and door_locks.is_locked(self, object.lock)
end

local door: types.Kind<Door> = {
    -- Uses the key `with`, or else every key that fits.
    use = function(self, sim, who, with)
        if is_behind(self, sim, who) then
            sim:destroy(self)
            return
        end
        for _, object in if with then { with } else sim:get_held(who) do
            if is_matching_key(self, object) then
                door_locks.open(self, object.lock)
                sim:destroy(object)
            end
        end
        if self.lock and not door_locks.has_locks_left(self) then
            sim:destroy(self)
        end
    end,
    -- Each lock is a band across the door, in the colour of its key until it is open.
    get_look = function(self)
        local first = self.lock
        if not first then
            return looks.make_box(self.box, BARRED_COLOR)
        end
        local count = self.lock_count or 1
        local size = vector.create(self.box.x, self.box.y / count, self.box.z)
        local bands: types.Look = {}
        for index = 0, count - 1 do
            local is_open = bit32.btest(self.open_locks or 0, bit32.lshift(1, index))
            local middle = size / 2 + vector.create(0, size.y * index, 0)
            looks.add_box(bands, size, middle, if is_open then OPEN_COLOR else looks.get_lock_color(first + index))
        end
        return bands
    end,
}

return door
