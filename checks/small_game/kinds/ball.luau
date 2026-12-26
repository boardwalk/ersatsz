-- Something to pick up and put down again. It disappears after the usual time.

local types = require("@sim")

local SIZE = vector.create(0.4, 0.4, 0.4)

local ball: types.Kind = {
    use = function(self, sim, who)
        if not self.owner then
            sim:give(self, who)
        end
    end,
    get_look = function()
        return { { shape = "box", size = SIZE, middle = SIZE / 2, color = vector.create(0.8, 0.3, 0.2) } }
    end,
}

return ball
