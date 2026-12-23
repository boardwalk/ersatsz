-- The planner: it has there be things to do near every player, and puts
-- them on the land where they will not be noticed coming.
--
-- Only the host runs it. A player has a turn about once a second, one
-- player's at a time, and the turn after sees what this one placed. What is
-- placed is there for good and for everyone, so what is near counts whoever
-- it was placed for, and in whatever order it is done.
--
-- Nothing is kept here from turn to turn. What a turn is given, and what it
-- gives back, is in types/planner.luau.

local types = require("@planner")

local AHEAD = 2 -- places they have not been to, kept near each player
local NEAR = 800 -- metres
local HARDLY = 10 -- seconds: noticed for less is not noticed

local function cost(spot: types.Spot): number
    return math.max(spot.noticed - HARDLY, 0) * 100
        + (if spot.seen then 0 else 50)
        + (if spot.faces then 0 else 4)
        + spot.uneven
end

local planner: types.Planner = {
    step = function(player, world)
        -- One who flies is looking the world over, not playing in it.
        if player.flying then
            return nil
        end
        local untried = 0
        for _, place in world:find_near(player.at, NEAR) do
            if not player:has_entered(place) then
                untried += 1
            end
        end
        if untried >= AHEAD then
            return nil
        end

        local inside = player.inside
        local from = if inside then inside.out else player.at
        local spots = world:find({ "dungeon" }, from, 400, 550)
        table.sort(spots, function(a, b)
            return cost(a) < cost(b)
        end)
        for _, spot in spots do
            -- With something still to do, one in the open is let be until
            -- they are under the ground.
            if spot.noticed > HARDLY and not player.inside and untried > 0 then
                return 10
            end
            if world:can_walk(from, spot) and world:place(spot) then
                return nil
            end
        end
        return 30
    end,
}

return planner
