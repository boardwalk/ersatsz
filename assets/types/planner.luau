--!strict
-- What the planner's script is given, for the type checker and for editors,
-- brought in with require("@planner"). Written by
-- `ersatsz-luaucheck --write` from src/game/planner.cpp: change it there.

-- Where something is in the world, which the script is given and hands on,
-- and cannot look into. There is no such field: it only keeps this from
-- being taken for anything else.
export type At = { read __at: true }

-- Something that has been placed.
export type Place = {
    read kind: string,
    read number: number,
    -- Its middle.
    read at: At,
    -- Where its way out leads.
    read out: At,
}

-- Somewhere that something could be placed, and what it would cost.
export type Spot = {
    -- What kind of place could go there.
    read kind: string,
    -- Its middle.
    read at: At,
    -- For how many seconds players had it in sight with nothing there;
    -- being in sight of it now is a hundred thousand.
    read noticed: number,
    -- Whether its top is in sight from where it was looked for.
    read seen: boolean,
    -- Whether the way into it is on that side.
    read faces: boolean,
    -- By how many metres the ground there rises and falls.
    read uneven: number,
}

-- The player whose turn it is, as they are now: they go on while a turn
-- waits.
export type Player = {
    -- Where they are.
    read at: At,
    -- Whether they fly, as only an admin may.
    read flying: boolean,
    -- The place whose dungeon they are in, if any.
    read inside: Place?,
    -- Whether they have gone into a place.
    read been: (self: Player, place: Place) -> boolean,
}

export type World = {
    -- The places there are whose middles are that near, nearest first.
    read near: (self: World, at: At, metres: number) -> { Place },
    -- The spots where one of any of those kinds could go, between so many
    -- metres from somewhere and so many. This takes a while: the turn waits
    -- for it, and the game does not.
    read find: (self: World, kinds: { string }, from: At, nearest: number, furthest: number) -> { Spot },
    -- Whether what would go in a spot can be walked to. This takes a while,
    -- as find does.
    read way: (self: World, from: At, spot: Spot) -> boolean,
    -- Puts it there, and gives the place: or nil, if the ground will not do,
    -- or something else has been put there since.
    read place: (self: World, spot: Spot) -> Place?,
}

-- What the script gives back.
export type Planner = {
    -- A player's turn. It gives back how many seconds to leave them before
    -- their next, if more than one.
    step: (player: Player, world: World) -> number?,
}

return nil
