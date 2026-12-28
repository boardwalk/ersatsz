-- The lattice that dungeons are fitted into: columns of 20 m by 20 m, divided
-- into floors of 4 m. A spot is a column and a floor, as a vector: east, up and
-- south. All other measurements are in cells of half a metre.

local types = require("@dungeon")

type Side = types.Side

-- The request that the scripts for the rooms get.
export type Request = {
    -- The name of the plan.
    read kind: string,
    -- The size of the box that the rooms are cut out of. Positions are from its
    -- lowest corner.
    read size: vector,
    -- The middle of the bottom edge of the entrance, on the west side.
    read entrance: vector,
    -- Makes random numbers that depend only on the dungeon's seed and on `stream`, a
    -- whole number.
    read make_chance: (self: Request, stream: number) -> types.Chance,
}

local lattice = {
    COLUMN_CELLS = 40,
    FLOOR_CELLS = 8,
    CELL_METRES = 0.5,
    PASSAGE_HALF_WIDTH = 3,
    PASSAGE_HEIGHT = 9,
    -- The least distance from a doorway to the edge of its block, which leaves
    -- room for a ramp.
    DOORWAY_INSET = 9,
}

lattice.SPOT_CELLS = vector.create(lattice.COLUMN_CELLS, lattice.FLOOR_CELLS, lattice.COLUMN_CELLS)

local SIDES: { Side } = { "east", "south", "west", "north" }
lattice.SIDES = SIDES

local DIRECTIONS: { [Side]: vector } = {
    east = vector.create(1, 0, 0),
    south = vector.create(0, 0, 1),
    west = vector.create(-1, 0, 0),
    north = vector.create(0, 0, -1),
}
lattice.DIRECTIONS = DIRECTIONS

local OPPOSITES: { [Side]: Side } = { east = "west", south = "north", west = "east", north = "south" }
lattice.OPPOSITES = OPPOSITES

-- Returns the spot that a cell is in.
function lattice.get_spot(cell: vector): vector
    return cell // lattice.SPOT_CELLS
end

-- Returns the middle of a spot's bottom.
function lattice.get_center(spot: vector): vector
    local half = lattice.COLUMN_CELLS / 2
    return spot * lattice.SPOT_CELLS + vector.create(half, 0, half)
end

return lattice
