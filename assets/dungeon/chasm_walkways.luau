-- The parts of the walkways, slopes and pillar in a chasm, in cells.

local grid = require("./chasm_grid")
local lattice = require("./lattice")
local plans = require("./chasm_plan")
local rects = require("./rects")
local types = require("@dungeon")

type Side = types.Side
type Rect = rects.Rect
type Plan = plans.Plan

local walkways = {}

local THICKNESS = 2
-- The space inside a place, from its middle to a wall.
local INSIDE = grid.HALF - 1
local BALCONY_DEPTH = 5
local PILLAR_WIDTH = 8
-- From the middle of a walkway to the pillar beside it. The gap is 3 m.
local TO_PILLAR = 9
local WIDTH = 3

-- Makes a box from two opposite corners.
function walkways.make_box(a: vector, b: vector): types.Box
    local low = vector.min(a, b)
    return { low = low, size = vector.max(a, b) - low }
end

-- Returns a vector to the left of a side, or to the right.
local function get_across(side: Side): vector
    local direction = lattice.DIRECTIONS[side]
    return vector.create(direction.z, 0, direction.x)
end

local function get_tile_rects(plan: Plan, tile: plans.Tile): { Rect }
    local middle = grid.get_middle(tile.place)
    local half = tile.half_width
    local list = {}
    if not tile.is_broken then
        local corner = vector.create(half, 0, half)
        table.insert(list, rects.make_between(middle - corner, middle + corner))
    end
    for _, side in lattice.SIDES do
        local direction, across = lattice.DIRECTIONS[side], get_across(side)
        local is_open = plans.is_chasm(plan, grid.get_neighbor(tile.place, side))
        local edge = middle + direction * (if is_open then grid.HALF else INSIDE)
        if tile.arms[side] then
            local from = middle + direction * WIDTH
            table.insert(list, rects.make_between(from - across * half, edge + across * half))
        end
        if tile.balconies[side] then
            local from = edge - direction * BALCONY_DEPTH
            table.insert(list, rects.make_between(from - across * INSIDE, edge + across * INSIDE))
        end
    end
    return list
end

local function add_slabs(plan: Plan, parts: { types.Part })
    for storey = 0, grid.STOREYS - 1 do
        local list = {}
        for _, tile in plan.tiles do
            if tile.place.y == storey then
                for _, rect in get_tile_rects(plan, tile) do
                    table.insert(list, rect)
                end
            end
        end
        local top = grid.get_middle(vector.create(0, storey, 0)).y
        for _, rect in rects.split(list) do
            table.insert(parts, {
                shape = "box" :: "box",
                low = vector.create(rect.west, top - THICKNESS, rect.north),
                size = vector.create(rect.east - rect.west, THICKNESS, rect.south - rect.north),
            })
        end
    end
end

-- Goes down in three ramps, with a flat piece before and after each.
local function add_slope(plan: Plan, slope: plans.Slope, parts: { types.Part })
    local direction = lattice.DIRECTIONS[slope.side]
    local across = get_across(slope.side) * WIDTH
    local start = grid.get_middle(slope.top) - direction * grid.HALF
    local function add_flat(from: number, to: number, drop: number)
        local a = start + direction * from - across - vector.create(0, drop, 0)
        local b = start + direction * to + across - vector.create(0, drop + THICKNESS, 0)
        local box = walkways.make_box(a, b)
        table.insert(parts, { shape = "box" :: "box", low = box.low, size = box.size })
    end
    for step = 0, 2 do
        local from = 1 + 11 * step
        local a = start + direction * from - across - vector.create(0, 4 * step, 0)
        local b = start + direction * (from + 8) + across - vector.create(0, 4 * step + 4, 0)
        local box = walkways.make_box(a, b)
        table.insert(parts, {
            shape = "ramp" :: "ramp",
            low = box.low,
            size = box.size,
            high_side = lattice.OPPOSITES[slope.side],
        })
        if step < 2 then
            add_flat(from + 8, from + 11, 4 * step + 4)
        end
    end
    -- At the wall of a room, the doorway's floor takes the place of the flat piece.
    if plans.is_chasm(plan, grid.get_neighbor(slope.top, lattice.OPPOSITES[slope.side])) then
        add_flat(0, 1, 0)
    end
    if plans.is_chasm(plan, slope.top + direction * 2 - vector.create(0, 1, 0)) then
        add_flat(31, 32, grid.STOREY_CELLS)
    end
end

-- Returns the middle of the pillar's top.
function walkways.get_pillar_top(plan: Plan): vector?
    local pillar = plan.pillar
    if pillar == nil then
        return nil
    end
    local direction = lattice.DIRECTIONS[pillar.side]
    return grid.get_middle(pillar.place) + direction * (TO_PILLAR + PILLAR_WIDTH / 2 - 2 * grid.HALF)
end

function walkways.make_parts(plan: Plan): { types.Part }
    local parts: { types.Part } = {}
    add_slabs(plan, parts)
    for _, slope in plan.slopes do
        add_slope(plan, slope, parts)
    end
    local top = walkways.get_pillar_top(plan)
    if top then
        local corner = vector.create(PILLAR_WIDTH / 2, 0, PILLAR_WIDTH / 2)
        local bottom = vector.create(top.x, 0, top.z)
        local box = walkways.make_box(bottom - corner, top + corner)
        table.insert(parts, { shape = "box" :: "box", low = box.low, size = box.size })
    end
    return parts
end

local function has_inside(parts: { types.Part }, point: vector): boolean
    for _, part in parts do
        local offset = point - part.low
        local size = part.size
        if
            offset.x >= 0
            and offset.y >= 0
            and offset.z >= 0
            and offset.x < size.x
            and offset.y < size.y
            and offset.z < size.z
        then
            return true
        end
    end
    return false
end

-- Returns true if nothing is between two points in the chasm.
function walkways.can_see(plan: Plan, parts: { types.Part }, from: vector, to: vector): boolean
    local way = to - from
    local steps = math.ceil(vector.magnitude(way) / 2)
    for step = 0, steps do
        local point = from + way * (step / steps)
        if not plans.is_chasm(plan, grid.get_place(point)) or has_inside(parts, point) then
            return false
        end
    end
    return true
end

return walkways
