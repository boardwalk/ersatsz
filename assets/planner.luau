-- Decides when to place something to do near a player, and which spot is best.
-- Only the host runs it. Each player has a turn about once a second, one
-- player at a time. Everything placed is there for good and for everyone, so
-- places near a player count whoever they were placed for. Nothing is
-- remembered between turns.

local types = require("@planner")

local AHEAD = 2 -- places near each player that they have not entered
local NEAR = 800 -- metres
local HARDLY = 10 -- seconds that ground can be seen without being noticed

-- The first dungeon near a player is a crypt, and the others are small random ones.
local function get_cost(spot: types.Spot, wanted: string): number
    return (if spot.plan == wanted then 0 else 200)
        + math.max(spot.noticed - HARDLY, 0) * 100
        + (if spot.seen then 0 else 50)
        + (if spot.faces then 0 else 4)
        + spot.uneven
end

local planner: types.Planner = {
    step = function(player, world)
        -- Someone who flies is looking round, not playing.
        if player.flying then
            return nil
        end
        local untried = 0
        local wanted = "crypt"
        for _, place in world:find_near(player.at, NEAR) do
            if place.plan == "crypt" then
                wanted = "random"
            end
            if not player:has_entered(place) then
                untried += 1
            end
        end
        if untried >= AHEAD then
            return nil
        end

        local inside = player.inside
        local from = if inside then inside.out else player.at
        local spots = world:find({ "crypt", "random" }, from, 400, 550)
        table.sort(spots, function(a, b)
            return get_cost(a, wanted) < get_cost(b, wanted)
        end)
        for _, spot in spots do
            -- With something left to do, wait until the player is underground.
            if spot.noticed > HARDLY and not player.inside and untried > 0 then
                return 10
            end
            if world:can_walk(from, spot) and world:place("dungeon", spot) then
                return nil
            end
        end
        return 30
    end,
}

return planner
