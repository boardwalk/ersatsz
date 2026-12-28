-- Brings a place without rooms: a block of stone on the ground.

local grounds = require("@dungeon")
local types = require("@sim")

local SIZE = 16 -- cells

local cairn: types.Kind & grounds.Ground = {
    plans = { "cairn" },

    get_claim = function(_plan)
        return { size = vector.create(SIZE, 0, SIZE), uneven = 80, height = 8 }
    end,

    get_outside = function(_place, land)
        local lowest = land:measure(vector.zero, vector.create(SIZE, 0, SIZE))
        return {
            parts = {
                {
                    shape = "box",
                    low = vector.create(4, math.floor(lowest), 4),
                    size = vector.create(8, 8, 8),
                },
            },
            holes = {},
            blocked = { { low = vector.create(4, 0, 4), size = vector.create(8, 0, 8) } },
            entrance = vector.create(0, land:get_height(0, 0), 0),
            objects = {},
            values = {},
        }
    end,
}

return cairn
