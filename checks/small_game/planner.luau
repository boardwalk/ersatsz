-- Keeps two places near each player that they have not entered. Both of the first two count
-- as near from either one, so that no search is going on that a check does not expect.

local types = require("@planner")

local planner: types.Planner = {
    step = function(player, world)
        local untried = 0
        for _, place in world:find_near(player.at, 2000) do
            untried += if player:has_entered(place) then 0 else 1
        end
        if untried >= 2 then
            return nil
        end
        local from = if player.inside then player.inside.entrance else player.at
        for _, spot in world:find("tower", { "hall" }, from, 400, 550) do
            if world:can_walk(from, spot) and world:place(spot) then
                return nil
            end
        end
        return 30
    end,
}

return planner
