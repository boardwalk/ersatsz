--!strict
-- The types that the checks of the game use, from require("@check"). main.cpp has the
-- functions. Places are in metres from the middle of a world: east, up and south.

export type Box = { low: vector, size: vector }

-- An object, as it was when the check asked for it.
export type Object = {
    read id: number,
    read kind: string,
    -- The id of its holder, if it is held.
    read owner: number?,
    read place: vector,
    -- Objects are ids here, and places are offsets from the middle.
    read values: { [string]: any },
}

-- A world of its own, with the game's kinds.
export type World = {
    -- Returns the character's id.
    read add_character: (self: World, place: vector) -> number,
    read move_character: (self: World, id: number, place: vector) -> (),
    -- Holds the named buttons down, and no others, until this is called again.
    read hold: (self: World, id: number, buttons: { string }) -> (),
    -- Pushes the stick until this is called again. Zero lets go of it.
    read push: (self: World, id: number, way: vector) -> (),

    -- The object is there after a step. For a value that is an object or a place, use
    -- { object = id } or { place = place }.
    read add_object: (self: World, kind: string, place: vector, values: { [string]: any }?) -> (),
    read remove_site: (self: World, site: number) -> (),
    -- Returns those of one kind, lowest id first.
    read find_objects: (self: World, kind: string) -> { Object },

    read step: (self: World, ticks: number) -> (),
    -- Lets world time pass without any ticks, as while the world is closed.
    read skip_seconds: (self: World, seconds: number) -> (),
}

export type Check = {
    read make_world: (ground: { Box }) -> World,
    read expect: (ok: boolean, what: string) -> (),
}

return nil
