-- Counts how often it is used.

local types = require("@sim")

type Bell = {
    rung: number?,
}

local bell: types.Kind<Bell> = {
    use = function(self)
        self.rung = (self.rung or 0) + 1
    end,
}

return bell
