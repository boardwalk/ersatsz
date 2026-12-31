-- A sign on a post. The interface shows its text above it (assets/interface/labels.luau).

local types = require("@sim")

type Signpost = {
    text: string,
}

local WOOD = vector.create(0.42, 0.28, 0.15)
local HEIGHT = 1.3 -- metres

local signpost: types.Kind<Signpost> = {
    get_look = function()
        return {
            { shape = "box", size = vector.create(0.1, HEIGHT, 0.1), middle = vector.create(0, HEIGHT / 2, 0), color = WOOD },
            { shape = "box", size = vector.create(0.06, 0.4, 0.9), middle = vector.create(-0.08, HEIGHT - 0.2, 0), color = WOOD },
        }
    end,
}

return signpost
