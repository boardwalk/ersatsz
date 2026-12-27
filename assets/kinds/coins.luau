-- A pile of coins. A character that uses it adds it to the coins it has.

local types = require("@sim")
local coins = require("@game/kinds/shared/coins")

type Coins = {
    amount: number,
}

local SIZE = vector.create(0.3, 0.12, 0.3)
local COLOR = vector.create(0.95, 0.75, 0.20)

local pile: types.Kind<Coins> = {
    use = function(self, sim, who)
        if self.owner == nil then
            coins.add(sim, who, self.amount)
            sim:destroy(self)
        end
    end,
    get_look = function()
        return { { shape = "box", size = SIZE, middle = vector.create(0, SIZE.y / 2, 0), color = COLOR } }
    end,
}

return pile
