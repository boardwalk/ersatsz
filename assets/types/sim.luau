--!strict
-- The types that the scripts of kinds use, from require("@sim").
-- `ersatsz-luaucheck --write` generates this file from src/sim/scripts.cpp, so
-- make changes there. docs/simulation.md explains objects and turns.

-- A position in the world. Scripts can pass it on but not look inside: the
-- field does not exist, and only keeps other tables from being accepted.
export type Place = { read __place: true }

-- Any object or character.
export type Handle = {
    read kind: string,
    -- Whoever holds it, or nil if it lies in the world.
    read owner: Object?,
    -- In metres per second.
    read velocity: vector,
}

-- Another object. Its values can be read and set by name, and are nil if it
-- does not have them. They depend on its kind, so they are not type-checked.
export type Object = {
    read kind: string,
    read owner: Object?,
    read velocity: vector,
    [string]: any,
}

-- The object whose turn it is, with the values of its kind.
export type Self<Carrying = {}> = Handle & {
    -- Moves it at a velocity for this tick, if it can walk.
    read go: (self: Handle, velocity: vector) -> (),
} & Carrying

-- The values that objects and messages can have.
export type Value = boolean | number | string | vector | Handle | Place
export type Values = { [string]: Value? }

-- A place to lie at, or an object or character to hold it.
export type Where = Place | Handle

-- A message, with its values by name. They are not type-checked.
export type Message = { read what: string, read from: Object?, read [string]: any }

-- The simulation. The changes that a turn asks for are applied together when
-- the tick ends, or not at all.
export type Sim = {
    -- Returns the characters, and the objects that lie in the world, within a
    -- distance of this one, lowest id first. A partition gets everything in it.
    read find_near: (self: Sim, me: Handle, metres: number) -> { Object },
    -- Returns the offset in metres from this object to the other.
    read get_offset: (self: Sim, me: Handle, other: Handle) -> vector,
    -- Returns what an object or character holds, lowest id first.
    read get_held: (self: Sim, by: Handle) -> { Object },
    -- Returns the messages sent to this object since its last turn.
    read get_messages: (self: Sim, me: Handle) -> { Message },
    -- Sends a message to another object, for its next turn. It may never be read.
    read send: (self: Sim, to: Handle, what: string, with: Values?) -> (),
    -- Sends a message to the host, which reads it after the tick.
    read send_to_world: (self: Sim, what: string, with: Values?) -> (),
    -- Makes an object, which exists from the next tick. Returns nil if there is
    -- no such kind.
    read make: (self: Sim, kind: string, where: Where, carrying: Values?) -> Object?,
    -- Gives an object to another holder, or puts it down at a place.
    read give: (self: Sim, object: Handle, where: Where) -> (),
    -- Destroys an object and everything it holds.
    read destroy: (self: Sim, object: Handle) -> (),
}

-- A script returns one of these, with either function or both. `Carrying` is
-- the type of the object's values. Nothing checks that an object is made with
-- all of them.
export type Kind<Carrying = {}> = {
    -- Runs every tick for each object of the kind that lies in the world.
    step: ((self: Self<Carrying>, sim: Sim) -> ())?,
    -- Runs when a player's character uses the object. `with` is another object
    -- that the character chose to use it with. Without this function, the
    -- object cannot be used.
    used: ((self: Self<Carrying>, sim: Sim, who: Object, with: Object?) -> ())?,
}

return nil
