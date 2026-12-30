-- Something to pick up, which says itself how long it stays when it is put down. One that is
-- a log has a body that lies across the way.

local types = require("@sim")

type Parcel = {
    -- In seconds. Without it, the parcel stays for good.
    lasts: number?,
    is_log: boolean?,
}

local LOG: types.Body = {
    shape = "capsule",
    from = vector.create(0, 0.125, -0.5),
    to = vector.create(0, 0.125, 0.5),
    radius = 0.125,
}

local parcel: types.Kind<Parcel> = {
    use = function(self, sim, who)
        sim:give(self, who)
    end,
    get_decay_time = function(self)
        return self.lasts or math.huge
    end,
    get_body = function(self)
        return if self.is_log then LOG else nil
    end,
}

return parcel
