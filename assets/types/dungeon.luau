--!strict
-- The types that the scripts of dungeons use, from require("@dungeon").
-- `ersatsz-luaucheck --write` generates this file from
-- src/dungeon/interior.cpp, so make changes there. docs/dungeons.md explains
-- how dungeons are made.

-- Random numbers that are the same on every machine.
export type Chance = {
    -- Returns a whole number from 0 to `count` - 1.
    read choose_below: (self: Chance, count: number) -> number,
}

export type Request = {
    -- The name of one of the generator's kinds.
    read kind: string,
    -- The size of the envelope. All sizes and positions are in cells of half a
    -- metre: east, up and south. Positions are from its lowest corner.
    read size: vector,
    -- The middle of the bottom edge of the entrance, on the west side.
    read entrance: vector,
    -- The attempt to start with. The ones before it are known to fail.
    read first_attempt: number,
    -- Makes random numbers that depend only on the dungeon's seed and on
    -- `stream`, a whole number.
    read make_chance: (self: Request, stream: number) -> Chance,
}

export type Side = "east" | "south" | "west" | "north"

export type Box = { low: vector, size: vector }

-- Something solid that stands in the air. A ramp rises towards its high side.
export type Part = {
    shape: "box" | "ramp",
    low: vector,
    size: vector,
    high_side: Side?,
}

-- An object that is there at the start, with its first values.
export type Object = {
    kind: string,
    at: vector,
    values: { [string]: boolean | number | string | vector },
}

-- What is inside the envelope. Everything that is not air is rock.
export type Level = {
    -- The number of the attempt that worked.
    attempt: number,
    -- The air of each room and passage.
    spaces: { { Box } },
    parts: { Part },
    objects: { Object },
    -- The middle of the exit's foot, and one of the two sides that it faces.
    exit: { at: vector, side: Side }?,

    -- The rest is for tests.

    -- A walk that goes in, everywhere, and out of the exit.
    circuit: { vector },
    room_names: { string },
    -- Ways that must be closed: up each drop, and through each locked door.
    drops: { { from: vector, to: vector } },
    doors: { { from: vector, to: vector } },
}

export type Kind = {
    read name: string,
    -- The usual size of its envelope: columns east, floors, and columns south.
    read shape: vector,
}

-- assets/dungeon/main.luau returns this.
export type Generator = {
    read kinds: { read [number]: Kind },
    -- Returns nil if no attempt works out.
    generate: (request: Request) -> Level?,
    -- Returns each room design by itself, for tests.
    make_samples: () -> { Level },
}

return nil
