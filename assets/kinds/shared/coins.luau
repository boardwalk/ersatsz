-- Coins, for whatever pays them out. A character has them in one pile.

local types = require("@sim")

local coins = {}

-- Gives a character new coins. Call it at most once in a turn.
function coins.add(sim: types.Sim, who: types.Object, amount: number)
    for _, object in sim:get_held(who) do
        if object.kind == "coins" then
            amount += object.amount
            sim:destroy(object)
        end
    end
    sim:make("coins", who, { amount = amount })
end

return coins
