-- The planner: it has there be things to do near every player, and puts
-- them on the land where they will not be noticed coming.
--
-- Only the host runs it. A player has a turn about once a second, one
-- player's at a time, and the turn after sees what this one placed. What is
-- placed is there for good and for everyone, so what is near counts whoever
-- it was placed for, and in whatever order it is done.
--
-- step gives back how many seconds to leave that player before their next
-- turn, if more than one. Nothing is kept here from turn to turn.
--
--   player.at             where they are
--   player.flying         whether they fly, as only an admin may
--   player.inside         the place whose dungeon they are in, if any
--   player:been(place)    whether they have gone into it
--
--   world:near(at, metres)
--       the places there are whose middles are that near, nearest first
--   world:find(kinds, from, nearest, furthest)
--       the spots where one of any of those kinds could go, so many metres
--       from a place
--   world:way(from, spot)
--       whether what would go in a spot can be walked to
--   world:place(spot)
--       puts it there, and gives the place: or nil, if the ground will not
--       do, or something else has been put there since
--
-- find and way take a while: the turn waits for them, and the game does
-- not. In that time the player has gone on, and player says where to.
--
-- A place has a kind, a number, at and out, which is where its way out
-- leads. A spot has a kind, at, and what it would cost:
--
--   noticed   for how many seconds players had it in sight with nothing
--             there; being in sight of it now is a hundred thousand
--   seen      whether its top is in sight from where it was looked for
--   faces     whether the way into it is on that side
--   uneven    by how many metres the ground there rises and falls

local AHEAD = 2 -- places they have not been to, kept near each player
local NEAR = 800 -- metres
local HARDLY = 10 -- seconds: noticed for less is not noticed

local function cost(spot)
    return math.max(spot.noticed - HARDLY, 0) * 100
        + (if spot.seen then 0 else 50)
        + (if spot.faces then 0 else 4)
        + spot.uneven
end

return {
    step = function(player, world)
        -- One who flies is looking the world over, not playing in it.
        if player.flying then
            return
        end
        local untried = 0
        for _, place in world:near(player.at, NEAR) do
            if not player:been(place) then
                untried += 1
            end
        end
        if untried >= AHEAD then
            return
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
            if world:way(from, spot) and world:place(spot) then
                return
            end
        end
        return 30
    end,
}
