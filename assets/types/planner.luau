--!strict
-- The types that the planner's script uses, from require("@planner").
-- `ersatsz-luaucheck --write` generates this file from src/game/planner.cpp,
-- so make changes there.

local types = require("@sim")

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Position = types.Position

-- An object, as the scripts of kinds see others. It only has values while it is awake.
export type Object = types.Object

-- A place that is in the world.
export type Place = {
    -- The object that brought it.
    read object: Object,
    -- The plan of its dungeon.
    read plan: string,
    -- The middle of the place.
    read at: Position,
    -- Where a walk to it ends.
    read entrance: Position,
}

-- Ground where a place could go.
export type Spot = {
    -- The plan that fits here.
    read plan: string,
    -- The middle of the spot.
    read at: Position,
    -- How many seconds players have seen this ground empty, or 100,000 if
    -- one can see it now.
    read noticed: number,
    -- True if its top can be seen from the position searched from.
    read seen: boolean,
    -- How many metres east of that position its middle is.
    read east: number,
    -- The difference in metres between its highest and lowest ground.
    read uneven: number,
}

-- Fields give their current values, which can change while a turn waits.
export type Player = {
    read at: Position,
    read character: Object,
    -- The place that the player is inside, if any.
    read inside: Place?,
}

export type World = {
    -- Returns the places within a distance, nearest first.
    read find_near: (self: World, at: Position, metres: number) -> { Place },
    -- Returns the spots where an object of this kind could go with one of its plans, between
    -- two distances in metres. The script of the kind says how much ground each plan needs.
    -- `noticed` is only right up to `most_noticed`, which saves time in hills.
    -- This is slow: the turn waits for it, but the game goes on.
    read find: (self: World, kind: string, plans: { string }, from: Position, nearest: number, furthest: number, most_noticed: number?) -> { Spot },
    -- Returns true if the player could walk to the spot. Slow, like find.
    read can_walk: (self: World, from: Position, spot: Spot) -> boolean,
    -- Makes the object that the spot was found for, which brings its ground. Returns nil if the
    -- ground is unsuitable or something else has been placed there since.
    read place: (self: World, spot: Spot) -> Place?,
    -- Returns everyone who is in the world, longest first.
    read get_players: (self: World) -> { Player },
    -- Returns the nearest free position to a player that one can walk to from there.
    read find_free_beside: (self: World, player: Player) -> Position,
    -- Returns where new players start if the program was told, with --start.
    read get_given_start: (self: World) -> Position?,
    -- Returns a position on the ground, in metres from the middle of the map.
    read get_land_position: (self: World, east: number, south: number) -> Position,
    -- Returns the height of the ground in metres above the sea.
    read get_height: (self: World, at: Position) -> number,
    -- Returns a random whole number, including both ends.
    read choose_number: (self: World, least: number, most: number) -> number,
}

-- The script returns one of these.
export type Planner = {
    -- Runs a player's turn. Returns the seconds until their next one, which
    -- is 1 if omitted.
    step: (player: Player, world: World) -> number?,
    -- Returns where a new player starts, who is not in the world yet. Everyone waits for
    -- this, and what it places is there at once.
    start: (world: World) -> Position,
}

return nil
