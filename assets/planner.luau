-- Decides when to place something to do near a player, and which spot is best, and where new
-- players start. Only the host runs it. Each player has a turn about once a second, one
-- player at a time. Everything placed is there for good and for everyone, so places near a
-- player count whoever they were placed for. Nothing is remembered between turns.

local types = require("@planner")
local visits = require("@game/kinds/shared/visits")

local AHEAD = 2 -- places near each player that they have not entered
local NEAR = 800 -- metres
local HARDLY = 10 -- seconds that ground can be seen without being noticed

-- The first player starts here, in metres from the middle of the map: dry country with
-- flat-topped hills and canyons.
local START_EAST, START_SOUTH = -16347100, -7196700
-- Others start this near, if nobody is there to start beside.
local START_REACH = 3000 -- metres
local START_HEIGHT = 10 -- metres above the sea, at least
local START_ATTEMPTS = 8

-- `from` is where a search starts. `is_hidden` is set for someone who would not see a place
-- appear.
type Someone = {
    at: types.Position,
    from: types.Position,
    is_hidden: boolean,
    has_entered: (types.Place) -> boolean,
}

-- The first dungeon near a player is a crypt, and the others are small random ones.
local function get_cost(spot: types.Spot, wanted: string): number
    return (if spot.plan == wanted then 0 else 200)
        + math.max(spot.noticed - HARDLY, 0) * 100
        + (if spot.seen then 0 else 50)
        + (if spot.east >= 0 then 0 else 4) -- the entrance is on the west side
        + spot.uneven
end

-- Returns true if it placed something, or the seconds until it is worth trying again.
local function add_place_ahead(world: types.World, someone: Someone): (boolean, number?)
    local untried = 0
    local wanted = "crypt"
    for _, place in world:find_near(someone.at, NEAR) do
        if place.plan == "crypt" then
            wanted = "random"
        end
        if not someone.has_entered(place) then
            untried += 1
        end
    end
    if untried >= AHEAD then
        return false, nil
    end
    -- With something left to do, a spot in plain sight is no use however well it is seen.
    local most_noticed = if untried > 0 then HARDLY else math.huge
    local spots = world:find("dungeon", { "crypt", "random" }, someone.from, 400, 550, most_noticed)
    table.sort(spots, function(a, b)
        return get_cost(a, wanted) < get_cost(b, wanted)
    end)
    for _, spot in spots do
        -- With something left to do, wait until the player is underground.
        if spot.noticed > HARDLY and not someone.is_hidden and untried > 0 then
            return false, 10
        end
        if world:can_walk(someone.from, spot) and world:place(spot) then
            return true, nil
        end
    end
    return false, 30
end

-- Returns false if there is nothing to do near a new player at this position.
local function prepare_start(world: types.World, at: types.Position): boolean
    local someone: Someone = {
        at = at,
        from = at,
        is_hidden = false,
        has_entered = function()
            return false
        end,
    }
    while add_place_ahead(world, someone) do
    end
    return #world:find_near(at, NEAR) > 0
end

local function choose_dry_position(world: types.World): types.Position
    local at: types.Position
    for _ = 1, 200 do
        at = world:get_land_position(
            START_EAST + world:choose_number(-START_REACH, START_REACH),
            START_SOUTH + world:choose_number(-START_REACH, START_REACH)
        )
        if world:get_height(at) >= START_HEIGHT then
            break
        end
    end
    return at
end

local planner: types.Planner = {
    step = function(player, world)
        -- Someone who flies is looking round, not playing.
        if player.character.flying then
            return nil
        end
        local inside = player.inside
        local _, wait = add_place_ahead(world, {
            at = player.at,
            from = if inside then inside.entrance else player.at,
            is_hidden = inside ~= nil,
            has_entered = function(place)
                return visits.has_entered(player.character, place.object)
            end,
        })
        return wait
    end,

    start = function(world)
        -- So that people meet.
        local first = world:get_players()[1]
        if first then
            return world:find_free_beside(first)
        end
        local given = world:get_given_start()
        if given then
            prepare_start(world, given)
            return given
        end
        local at = world:get_land_position(START_EAST, START_SOUTH)
        if #world:find_near(at, NEAR) > 0 then
            -- Somebody has started there.
            at = choose_dry_position(world)
        end
        for _ = 2, START_ATTEMPTS do
            if prepare_start(world, at) then
                break
            end
            at = choose_dry_position(world)
        end
        return at
    end,
}

return planner
