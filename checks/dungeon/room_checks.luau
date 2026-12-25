-- Checks the room designs of dungeons. Returns a list like plan_checks.luau.

local lattice = require("./lattice")
local rooms = require("./rooms")

local COLUMN, FLOOR = lattice.COLUMN_CELLS, lattice.FLOOR_CELLS
local HALF_WIDTH, HEIGHT = lattice.PASSAGE_HALF_WIDTH, lattice.PASSAGE_HEIGHT
local UP = vector.create(0, 1, 0)

local function is_in_box(box, cell)
    local from = cell - box.low
    return vector.min(from, vector.zero) == vector.zero and vector.max(from, box.size - vector.one) == box.size - vector.one
end

local function is_in_any(boxes, cell)
    for _, box in boxes do
        if is_in_box(box, cell) then
            return true
        end
    end
    return false
end

local function has_overlap(a, b)
    local low = vector.max(a.low, b.low)
    local high = vector.min(a.low + a.size, b.low + b.size)
    return low.x < high.x and low.y < high.y and low.z < high.z
end

-- Needs air for a body, and a floor or a part of the room below it.
local function can_stand_at(design, cell)
    return is_in_any(design.air, cell + UP)
        and not is_in_any(design.parts, cell + UP)
        and (not is_in_any(design.air, cell - UP) or is_in_any(design.parts, cell - UP))
end

local function can_stand_at_all(design, cells)
    for _, cell in cells do
        if not can_stand_at(design, cell) then
            return false
        end
    end
    return true
end

-- Returns true if no air of the room is in the way of a passage from the
-- doorway to the edge of the block. `outside` is the first cell of the passage.
local function is_clear_outside(design, outside, direction, across, length)
    for step = 0, length - 1 do
        for side = -HALF_WIDTH, HALF_WIDTH - 1 do
            for up = 0, design.size.y * FLOOR - 1 do
                local cell = vector.create(outside.x, up, outside.z) + direction * step + across * side
                if is_in_any(design.air, cell) then
                    return false
                end
            end
        end
    end
    return true
end

-- A doorway must be in the middle of a column, on a floor, and far enough from
-- the edge, with room for a passage and a drop.
local function is_valid_doorway(design, doorway)
    local direction = lattice.DIRECTIONS[doorway.side]
    local sill = doorway.sill
    local goes_east = direction.x ~= 0
    local goes_on = direction.x + direction.z > 0
    local along = if goes_east then sill.x else sill.z
    local middle = if goes_east then sill.z else sill.x
    local block = (if goes_east then design.size.x else design.size.z) * COLUMN
    local length = if goes_on then block - along else along
    -- A sill is the corner between two cells.
    local inside = if goes_on then sill - direction else sill
    local outside = if goes_on then sill else sill + direction
    local across = if goes_east then vector.create(0, 0, 1) else vector.create(1, 0, 0)
    local top = HEIGHT - 1 + (if doorway.takes_drop then FLOOR else 0)
    return middle % COLUMN == COLUMN / 2
        and sill.y % FLOOR == 0
        and length >= lattice.DOORWAY_INSET
        and sill.y // FLOOR + (if doorway.takes_drop then 3 else 2) <= design.size.y
        and is_in_any(design.air, inside + UP)
        and is_in_any(design.air, inside + UP * top)
        and is_clear_outside(design, outside, direction, across, length)
end

local function has_valid_doorways(design)
    for _, doorway in design.doorways do
        local path = doorway.path
        local from_sill = vector.abs(path[1] - doorway.sill)
        if
            not is_valid_doorway(design, doorway)
            or path[#path] ~= design.hub
            or from_sill.y ~= 0
            or from_sill.x + from_sill.z > 3
            or not can_stand_at_all(design, path)
        then
            return false
        end
    end
    return #design.doorways > 0
end

local function has_valid_boxes(design)
    -- Leaves rock around the air.
    local low = vector.create(4, 0, 4)
    local high = design.size * lattice.SPOT_CELLS - low
    for index, air in design.air do
        if vector.min(air.low, low) ~= low or vector.max(air.low + air.size, high) ~= high then
            return false
        end
        for other = index + 1, #design.air do
            if has_overlap(air, design.air[other]) then
                return false
            end
        end
    end
    for _, part in design.parts do
        if not (is_in_any(design.air, part.low) and is_in_any(design.air, part.low + part.size - vector.one)) then
            return false
        end
    end
    return #design.air > 0
end

-- A chest is two cells wide, and must stand clear of the plinth of the exit.
local function has_valid_chest(design)
    local chest = design.chest or design.keys[1]
    if not chest then
        return false
    end
    for _, corner in { vector.zero, vector.create(-1, 0, 0), vector.create(0, 0, -1), vector.create(-1, 0, -1) } do
        if not can_stand_at(design, chest + corner) then
            return false
        end
    end
    local gold = design.gold_path and design.gold_path[#design.gold_path]
    if not gold then
        return true
    end
    local away = vector.abs(chest - gold)
    return chest.y == gold.y and math.max(away.x, away.z) >= 3 and vector.magnitude(away) <= 6
end

local function has_valid_places(design)
    for _, key in design.keys do
        if key.y ~= design.hub.y then
            return false
        end
    end
    return (#design.keys >= 3 or design.gold_path ~= nil)
        and #design.spawners > 0
        and can_stand_at(design, design.hub)
        and can_stand_at_all(design, design.keys)
        and can_stand_at_all(design, design.spawners)
        and can_stand_at_all(design, design.gold_path or {})
        and has_valid_chest(design)
end

local function is_same_design(a, b)
    local same = a.size == b.size and a.hub == b.hub
    for index, air in a.air do
        same = same and air.low == b.air[index].low and air.size == b.air[index].size
    end
    for index, doorway in a.doorways do
        same = same and doorway.sill == b.doorways[index].sill and doorway.side == b.doorways[index].side
    end
    return same
end

return function()
    local results = {}
    local starts, goals, drops = 0, 0, 0
    for _, rotations in rooms.DESIGNS do
        local design = rotations[1]
        for quarter, rotated in rotations do
            local name = `the room design {design.name}, turned {quarter - 1} times,`
            table.insert(results, { ok = has_valid_boxes(rotated), what = `{name} has valid air and parts` })
            table.insert(results, { ok = has_valid_doorways(rotated), what = `{name} has valid doorways` })
            table.insert(results, { ok = has_valid_places(rotated), what = `{name} has valid places to stand` })
        end
        table.insert(results, {
            ok = is_same_design(rooms.rotate(rotations[4]), design)
                and rotations[2].doorways[1].side == lattice.OPPOSITES[rotations[4].doorways[1].side],
            what = `four quarter turns bring back the room design {design.name}`,
        })
        starts += if design.can_be_start then 1 else 0
        goals += if design.gold_path then 1 else 0
        for _, doorway in design.doorways do
            drops += if doorway.takes_drop then 1 else 0
        end
    end
    table.insert(results, {
        ok = starts > 0 and goals > 0 and drops > 0,
        what = "there are room designs for starts, goals and drops",
    })
    return results
end
