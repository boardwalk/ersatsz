--!strict
-- What the script of a kind of object is given, for the type checker and
-- for editors, brought in with require("@sim"). Written by
-- `ersatsz-luaucheck --write` from src/sim/scripts.cpp: change it there.

-- A spot in the world, which a script is given and hands on, and cannot
-- look into: scripts measure from objects, not from the world. There is no
-- such field: it only keeps a place from being taken for anything else.
export type Place = { read __place: true }

-- Any object, or a character: what of it is the simulation's to say.
export type Handle = {
    -- Its kind's name.
    read kind: string,
    -- What holds it, or nil if it lies.
    read owner: Object?,
    -- How fast it is going, in metres a second.
    read velocity: vector,
}

-- Another object, as a turn finds it: what it carries is there by name,
-- to be read and to be changed, and is nil if it carries nothing by that
-- name. What it is depends on the kind of the other, so it is not checked.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    [string]: any,
}

-- The object whose turn it is, with what its kind says it carries.
export type Self<Carrying = {}> = Handle & {
    -- Has it go at so many metres a second this tick, if it can move.
    read go: (self: Handle, velocity: vector) -> (),
} & Carrying

-- What an object may carry, and what may go with a message.
export type Value = boolean | number | string | vector | Handle | Place
export type Values = { [string]: Value? }

-- Whose an object is to be: a place, for it to lie there, or an object or a
-- character, to hold it.
export type Where = Place | Handle

-- What was said, who by, if it was an object, and whatever went with it by
-- name, which is not checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The simulation. All that a turn asks of it is done as the tick ends, or
-- none of it is.
export type Sim = {
    -- The live objects within so far of this one that lie, and the characters,
    -- lowest id first, and not itself. For a partition, all that lie in it.
    read near: (self: Sim, me: Handle, metres: number) -> { Object },
    -- How far the other is from this one, each way, in metres.
    read toward: (self: Sim, me: Handle, other: Handle) -> vector,
    -- What an object or a character holds, lowest id first.
    read held: (self: Sim, by: Handle) -> { Object },
    -- What has been said to this one since its last turn.
    read messages: (self: Sim, me: Handle) -> { Message },
    -- Says something to another object, which hears it in its next turn. It
    -- may go unheard.
    read send: (self: Sim, to: Handle, what: string, with: Values?) -> (),
    -- Says something to the world, which is whoever runs the simulation: it
    -- hears it as the tick ends.
    read world: (self: Sim, what: string, with: Values?) -> (),
    -- Makes an object, there from the next tick, and gives it at once: nil if
    -- there is no such kind.
    read make: (self: Sim, kind: string, where: Where, carrying: Values?) -> Object?,
    -- Gives an object to another owner.
    read give: (self: Sim, object: Handle, where: Where) -> (),
    -- Destroys an object, and all it holds.
    read destroy: (self: Sim, object: Handle) -> (),
}

-- What the script of a kind gives back: either of these, or both.
-- `Carrying` is what an object of the kind carries, by name. It is taken at
-- its word: nothing sees to it that an object is made with all of it.
export type Kind<Carrying = {}> = {
    -- A turn for each object of the kind, each tick.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- A turn when a player's character, `who`, uses one that it holds or
    -- that lies within its reach; and `with` is another object it holds, to
    -- use this one with, if it chose one. An object whose kind has no such
    -- function cannot be used.
    used: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,
}

return nil
