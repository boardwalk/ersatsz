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
    read position: vector,
    -- Objects are ids here, and positions are offsets from the middle.
    read values: { [string]: any },
}

-- A world of its own, with the game's kinds.
export type World = {
    -- Returns the character's id.
    read add_character: (self: World, position: vector) -> number,
    read move_character: (self: World, id: number, position: vector) -> (),
    -- Holds the named buttons down, and no others, until this is called again.
    read hold: (self: World, id: number, buttons: { string }) -> (),
    -- Pushes the stick until this is called again. Zero lets go of it.
    read push: (self: World, id: number, way: vector) -> (),
    -- Sets one control, each part from -1 to 1, until this is called again or `hold` is.
    read set_control: (self: World, id: number, name: string, value: vector) -> (),
    -- Sends a request to the character, as a panel does. Returns false if its kind does
    -- not take it.
    read ask: (self: World, id: number, name: string, values: { [string]: any }) -> boolean,
    -- A bot walks to each position in turn, and uses what it can on its way. Returns false
    -- if it takes longer than `seconds`.
    read walk: (self: World, id: number, positions: { vector }, seconds: number) -> boolean,

    -- The object is there after a step. For a value that is an object or a position, use
    -- { object = id } or { position = position }.
    read add_object: (self: World, kind: string, position: vector, values: { [string]: any }?) -> (),
    -- Tells the world which making of a dungeon is there, as when another place comes near.
    read make_dungeon_again: (self: World, dungeon: number, making: number) -> (),
    -- Returns those of one kind, lowest id first.
    read find_objects: (self: World, kind: string) -> { Object },

    read step: (self: World, ticks: number) -> (),
    -- Lets world time pass without any ticks, as while the world is closed.
    read skip_seconds: (self: World, seconds: number) -> (),
}

-- A way between two positions, on foot.
export type Way = { read from: vector, read to: vector }

-- A generated dungeon under a field. The scripts in assets/dungeon describe the parts.
export type Dungeon = {
    -- The lowest corner and the size of the box that its rooms are cut out of.
    read low: vector,
    read size: vector,
    -- Where a character starts, on the field.
    read start: vector,
    read circuit: { vector },
    read drops: { Way },
    read doors: { Way },
    -- What is solid.
    read pieces: { Box },
    -- The air of each room and passage.
    read spaces: { { Box } },
    read objects: { { read kind: string, read position: vector, read values: { [string]: any } } },
    -- Returns a world with the dungeon in it, as it is for a bot that only walks.
    read make_world: () -> World,
}

export type Check = {
    read make_world: (ground: { Box }) -> World,
    -- `shape` is the size of the envelope: columns east, floors, and columns south.
    -- Without it, the envelope has the usual size of the kind.
    read make_dungeon: (plan: string, seed: number) -> Dungeon,
    -- Returns every room design by itself. There is no exit, and no envelope.
    read make_room_samples: () -> { Dungeon },
    -- The names of all controls that a player has.
    read control_names: { string },
    read expect: (ok: boolean, what: string) -> (),
}

return nil
