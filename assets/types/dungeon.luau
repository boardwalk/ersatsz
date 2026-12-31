--!strict
-- The types that scripts which make ground use, from require("@dungeon").
-- `ersatsz-luaucheck --write` generates this file from
-- src/dungeon/interior.cpp, so make changes there. docs/dungeons.md explains
-- how dungeons are made.

-- Random numbers that are the same on every machine.
export type Chance = {
    -- Returns a whole number from 0 to `count` - 1.
    read choose_below: (self: Chance, count: number) -> number,
}

-- What a script is asked to make ground for. All sizes and positions are in cells of
-- half a metre: east, up and south. Positions are from the object that brings the ground,
-- which lies on the ground at the lowest corner of what it claims.
export type Place = {
    read plan: string,
    -- The ground that the object claims, east and south of it.
    read size: vector,
    -- Makes random numbers that depend only on the object's seed and on `stream`, a
    -- whole number.
    read make_chance: (self: Place, stream: number) -> Chance,
}

-- The land around the object, which only the function that is given it can measure.
-- Heights are in cells above the object, and may be between cells.
export type Land = {
    -- The size of the blocks that the land is drawn in. A hole must be made of whole ones.
    read block: number,
    read get_height: (self: Land, east: number, south: number) -> number,
    -- Returns the lowest and highest of the surface, over the whole blocks that the
    -- area touches. Only east and south count in the two corners.
    read measure: (self: Land, low: vector, high: vector) -> (number, number),
    -- Returns true if there is a wall of rock in the area.
    read has_wall: (self: Land, low: vector, high: vector) -> boolean,
}

-- The ground that a plan needs: its size east and south, how much the ground under it
-- may rise, and how high it stands above the ground.
export type Claim = {
    size: vector,
    uneven: number,
    height: number,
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

-- In radians, as in `sim:make_orientation`.
export type Angles = { yaw: number?, pitch: number?, roll: number? }

-- An object that is there at the start, with its first values. It may be between cells.
export type Object = {
    kind: string,
    at: vector,
    values: { [string]: boolean | number | string | vector },
    angles: Angles?,
}

-- What stands outside, on the ground that the object claims. Making it must be quick.
export type Outside = {
    -- The box that the rooms are cut out of, if it has any.
    inside: Box?,
    parts: { Part },
    -- Air that is cut out of the land, open to the sky.
    holes: { Box },
    -- What a walker has to go round. Only east and south count.
    blocked: { Box },
    -- Where a walk to it ends.
    entrance: vector,
    objects: { Object },
    -- Values for the object that brings it.
    values: { [string]: boolean | number | string | vector },
}

-- The rooms. Positions are from the lowest corner of the box that they are cut out of.
-- Everything in it that is not air is rock.
export type Level = {
    -- The air of each room and passage.
    spaces: { { Box } },
    parts: { Part },
    objects: { Object },
    -- The middle of the exit's opening and how it is turned, and the same for the foot of
    -- where it leads. Forward is the way through, and both may be between cells.
    exit: { middle: vector, angles: Angles?, to: vector?, to_angles: Angles? }?,

    -- The rest is for tests.

    -- A walk that goes in, everywhere, and out of the exit.
    circuit: { vector },
    room_names: { string },
    -- Ways that must be closed: up each drop, and through each locked door.
    drops: { { from: vector, to: vector } },
    doors: { { from: vector, to: vector } },
}

-- A kind of object brings ground if its script also has these. The same place and land
-- must always give the same ground, because only they are saved and sent.
export type Ground = {
    -- The names of the plans that it knows.
    read plans: { string },
    get_claim: (plan: string) -> Claim,
    -- Returns nil if the ground is unsuitable.
    get_outside: (place: Place, land: Land) -> Outside?,
    -- Returns nil if no attempt works out. `outside` is what get_outside returned. Only
    -- asked if that has a box for rooms.
    get_inside: ((place: Place, outside: Outside) -> Level?)?,
    -- Returns each room design by itself, for tests.
    make_samples: (() -> { Level })?,
}

return nil
