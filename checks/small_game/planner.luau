-- Keeps two places near each player that they have not entered. Both of the first two count
-- as near from either one, so that no search is going on that a check does not expect. New
-- players start beside the first, or where the checks have their land.

local types = require("@planner")

local function count_untried(world: types.World, at: types.Position, character: types.Object?): number
    local untried = 0
    for _, place in world:find_near(at, 2000) do
        untried += if character and character[`entered {place.object}`] then 0 else 1
    end
    return untried
end

local function make_tower(world: types.World, from: types.Position): boolean
    for _, spot in world:find("tower", { "hall" }, from, 400, 550) do
        if world:can_walk(from, spot) and world:place(spot) then
            return true
        end
    end
    return false
end

local planner: types.Planner = {
    step = function(player, world)
        if count_untried(world, player.at, player.character) >= 2 then
            return nil
        end
        local from = if player.inside then player.inside.entrance else player.at
        return if make_tower(world, from) then nil else 30
    end,

    start = function(world)
        local first = world:get_players()[1]
        if first then
            return world:find_free_beside(first)
        end
        local at = world:get_given_start() or world:get_land_position(-16347100, -7196700)
        while count_untried(world, at) < 2 and make_tower(world, at) do
        end
        return at
    end,
}

return planner
