-- Something to pick up, which says itself how long it stays when it is put down.

local types = require("@sim")

type Parcel = {
    -- In seconds. Without it, the parcel stays for good.
    lasts: number?,
}

local parcel: types.Kind<Parcel> = {
    use = function(self, sim, who)
        sim:give(self, who)
    end,
    get_decay_time = function(self)
        return self.lasts or math.huge
    end,
}

return parcel
