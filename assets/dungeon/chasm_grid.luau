-- The grid for dungeons around a chasm: columns of 8 m by 8 m, and storeys of 6 m.
-- A place is a column and a storey, as a vector: east, up and south, from 0.

local lattice = require("./lattice")
local types = require("@dungeon")

type Side = types.Side

local grid = {
    WIDTH = 9,
    STOREYS = 5,
    DEPTH = 11,
    -- Half the width of a column, in cells.
    HALF = 8,
    STOREY_CELLS = 12,
}

-- The place inside the entrance, and the size of the envelope that all this fits in.
grid.ENTRANCE = vector.create(0, 3, 5)
grid.SHAPE = vector.create(4, 11, 5)

local ORIGIN = vector.create(8, 28, 12)
local PLACE_CELLS = vector.create(2 * grid.HALF, grid.STOREY_CELLS, 2 * grid.HALF)

local SIDE_NUMBERS: { [Side]: number } = { east = 0, south = 1, west = 2, north = 3 }

function grid.is_inside(place: vector): boolean
    return place.x >= 0
        and place.x < grid.WIDTH
        and place.y >= 0
        and place.y < grid.STOREYS
        and place.z >= 0
        and place.z < grid.DEPTH
end

-- Returns a different number for each place, also for those just outside.
function grid.get_index(place: vector): number
    return (place.x + 1) + (grid.WIDTH + 2) * ((place.z + 1) + (grid.DEPTH + 2) * (place.y + 1))
end

function grid.get_side_index(place: vector, side: Side): number
    return grid.get_index(place) * 4 + SIDE_NUMBERS[side]
end

function grid.get_neighbor(place: vector, side: Side): vector
    return place + lattice.DIRECTIONS[side]
end

-- Returns the middle of a place's floor, in cells.
function grid.get_middle(place: vector): vector
    return ORIGIN + place * PLACE_CELLS + vector.create(grid.HALF, 0, grid.HALF)
end

-- Returns the place that a point in cells is in.
function grid.get_place(cell: vector): vector
    return (cell - ORIGIN) // PLACE_CELLS
end

-- Returns the two sides to the left and right of a direction.
function grid.get_turns(side: Side): { Side }
    return if side == "east" or side == "west" then { "north", "south" } else { "east", "west" }
end

return grid
